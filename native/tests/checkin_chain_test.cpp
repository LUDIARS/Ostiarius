// Domain: process-chain
// 来場者の端末の出席を、画面からのチェーンで受ける所。本人の確かめが先に届き、出席が一つだけ付くことを確かめる。
#include <string>
#include <vector>

#include "attestation/attestation.hpp"
#include "chain_world.hpp"
#include "checkin/attendance_sender.hpp"
#include "lapilli/crypto.hpp"
#include "lapilli/fs.hpp"
#include "lapilli/test/check.hpp"
#include "routes/chain_routes.hpp"
#include "routes/checkin_chains.hpp"
#include "routes/mobile_checkin_routes.hpp"
#include "routes/passkey_routes.hpp"
#include "temp_dir.hpp"

namespace {

using namespace ostiarius::test;
namespace chain = ostiarius::chain;
namespace checkin = ostiarius::checkin;
namespace face = ostiarius::face;
namespace routes = ostiarius::routes;
namespace server = ostiarius::server;
namespace store = ostiarius::store;

constexpr std::int64_t kNow = 1797235200000;
constexpr const char* kAttend = "/api/checkin/gateway-verify";
constexpr const char* kMe = "/api/auth/me";
constexpr const char* kVisitorToken = "visitor-access-token-0123456789";

Json fixture(const char* file) { return lapilli::json::parse(lapilli::fs::read_file_or_throw(std::string(OSTIARIUS_NATIVE_FIXTURES "/") + file, 256u << 20), {256u << 20, 64u << 20, 256}); }

const Json& passkey_case() {
    static const Json value = [] {
        const auto all = fixture("webauthn.json");
        for (const auto& one : all.at("finish")) {
            if (one.value("name", "") == "ok") return one.at("input");
        }
        throw std::runtime_error("fixture に ok が無い");
    }();
    return value;
}

struct Venue {
    TempDir dir;
    server::Turn turn;
    FakeOutside outside{turn};
    store::Store db = store::Store::open(dir.path / "ostiarius.db", [] { return kNow; });
    ostiarius::http_security::ChallengeStore challenges{120'000, [] { return kNow; }};
    ostiarius::attestation::GatewayKey key = ostiarius::attestation::GatewayKey::from_private_pem(fixture("attestation.json").at("privateKeyPem").get<std::string>());
    face::StaffSessionStore staff;
    checkin::AttendanceSender send = checkin::make_attendance_sender("http://aedilis.test", "gateway-token", outside.fetch());
    checkin::PasskeyCheckinService passkey{{db, challenges, "lan-test-1", "room-101", "cernere.example.test", "https://pwa.example.test", key, send, [] { return kNow; }}};
    bool has_profile = true;
    double grade = 2;
    chain::ScreenChains staff_chains{{.records = dir.path / "staff.db", .log = [](const std::string&) {}}, turn};
    chain::ScreenChains guests{{.records = dir.path / "guest.db", .log = [](const std::string&) {}}, turn};
    std::unique_ptr<server::App> app = make_app(turn);
    std::string visitor = new_key();

    Venue() {
        for (const auto& c : passkey_case().at("credentials")) {
            db.upsert_credential({c.at("userId").get<std::string>(), c.at("credentialId").get<std::string>(), c.at("publicKey").get<std::string>(),
                                  c.at("counter").get<std::int64_t>(), c.at("transports").get<std::vector<std::string>>(), {}});
        }
        for (const auto& challenge : passkey_case().at("challenges")) challenges.put(challenge.get<std::string>());
        outside.reply(kAttend, 200, Json{{"ok", true}, {"attendanceId", "a1"}, {"matchedReservation", nullptr}});
        outside.reply(kMe, 200, Json{{"id", "visitor-1"}});

        const auto profile = [this](const std::string&) -> std::optional<checkin::VantanUserProfile> {
            if (!has_profile) throw std::runtime_error("no profile");
            return checkin::VantanUserProfile{"ゲーム", grade, "氏名は出さない"};
        };
        const checkin::LoginCheckinDeps login{"http://cernere.test", "room-101", "lan-test-1", challenges, key, profile, db, outside.fetch(), {}, [] { return kNow; }};
        routes::add_passkey_checkin_chain(guests, passkey);
        routes::add_session_checkin_chain(guests, {login, send, turn});
        staff_chains.open();
        guests.open();
        routes::add_checkin_routes(app->router(), passkey, &guests);
        routes::add_mobile_checkin_routes(app->router(), {"", "", "http://aedilis.test", true, false, login, send, &guests});
        routes::add_chain_routes(app->router(), {staff_chains, guests, staff});
    }
    ~Venue() { outside.release(); }

    static std::string new_key() { return lapilli::crypto::base64url_encode(lapilli::crypto::random_bytes(32)); }

    Answer post(const std::string& path, const Json& body, const std::string& chain_key, std::vector<std::pair<std::string, std::string>> headers = {}) {
        if (!chain_key.empty()) headers.emplace_back(chain::kChainKeyHeader, chain_key);
        if (path == "/checkin/session") {
            const auto nonce = ask(*app, "POST", "/api/lan/nonce", Json::object(), {});
            headers.emplace_back("x-ostiarius-nonce", nonce.body.at("nonce").get<std::string>());
        }
        return ask(*app, "POST", path, body, headers);
    }
    Answer read(const std::string& id, const std::string& chain_key) {
        std::vector<std::pair<std::string, std::string>> headers;
        if (!chain_key.empty()) headers.emplace_back(chain::kChainKeyHeader, chain_key);
        return ask(*app, "GET", "/api/chains/" + id + "/1?afterSeq=0", {}, headers);
    }
};

Json passkey_body(const std::string& id) {
    auto body = lapilli::json::parse(passkey_case().at("body").get<std::string>());
    body["ctx"] = ctx(id);
    return body;
}

Json session_body(const std::string& id) { return Json{{"accessToken", kVisitorToken}, {"ctx", ctx(id)}}; }

} // namespace

LAPILLI_TEST("a passkey check-in says who it is first, and the attendance later, once") {
    Venue venue;
    venue.outside.hold(kAttend);
    const auto id = chain_id(1);
    const auto first = venue.post("/checkin/finish", passkey_body(id), venue.visitor);
    LAPILLI_CHECK_EQ(first.state(), std::string("pending"));
    LAPILLI_CHECK_EQ(step(first, "verify"), std::string("succeeded"));
    LAPILLI_CHECK_EQ(step(first, "record"), std::string("running"));
    // 出し直しても challenge の二重使用にはならず、今の様子が返る。
    LAPILLI_CHECK_EQ(venue.post("/checkin/finish", passkey_body(id), venue.visitor).state(), std::string("pending"));
    // 鍵が無ければ読めない。違う鍵には、無いものと同じ。
    LAPILLI_CHECK_EQ(venue.read(id, "").refused(), std::string("CHAIN_UNAUTHENTICATED"));
    LAPILLI_CHECK_EQ(venue.read(id, "short").refused(), std::string("CHAIN_UNAUTHENTICATED"));
    LAPILLI_CHECK_EQ(venue.read(id, Venue::new_key()).refused(), std::string("CHAIN_NOT_FOUND"));

    venue.outside.release();
    const auto last = read_to_end([&] { return venue.read(id, venue.visitor); });
    LAPILLI_CHECK_EQ(last.state(), std::string("succeeded"));
    LAPILLI_CHECK(last.body.at("data") == (Json{{"ok", true},
                                                {"attendance", Json{{"status", "recorded"}, {"attendanceId", "a1"}, {"matchedReservation", nullptr}}},
                                                {"method", "passkey"},
                                                {"assurance", "medium"}}));
    LAPILLI_CHECK_EQ(venue.outside.calls(kAttend), 1);

    // 同じ署名を、新しいチェーンでもう一度使うことはできない。
    LAPILLI_CHECK_EQ(step(venue.post("/checkin/finish", passkey_body(chain_id(2)), venue.visitor), "verify"), std::string("failed:challenge-expired:none"));
    LAPILLI_CHECK_EQ(venue.outside.calls(kAttend), 1);
    // 記録には、鍵も証明も残らない。
    venue.guests.stop();
    const auto file = read_file(venue.dir.path / "guest.db");
    LAPILLI_CHECK(file.find("key:") != std::string::npos);
    LAPILLI_CHECK_EQ(file.find(venue.visitor), std::string::npos);
    LAPILLI_CHECK_EQ(file.find("user-42"), std::string::npos);
}

LAPILLI_TEST("the one-shot passkey check-in is unchanged") {
    Venue venue;
    const auto answer = venue.post("/checkin/finish", lapilli::json::parse(passkey_case().at("body").get<std::string>()), "");
    LAPILLI_CHECK_EQ(answer.status, 200);
    LAPILLI_CHECK(answer.body.contains("attestation"));
    LAPILLI_CHECK(!answer.body.contains("chainState"));
}

LAPILLI_TEST("the attendance step says whether something may be left at Aedilis") {
    const std::vector<std::pair<int, std::string>> cases{
        {403, "failed:attendance-refused:none"}, {500, "failed:attendance-unreachable:unknown"}, {200, "failed:attendance-unreachable:unknown"}};
    for (const auto& [status, expected] : cases) {
        Venue venue;
        venue.outside.reply(kAttend, status, Json{{"ok", false}});
        const auto answer = venue.post("/checkin/finish", passkey_body(chain_id(1)), venue.visitor);
        LAPILLI_CHECK_EQ(answer.status, 200);
        LAPILLI_CHECK_EQ(answer.state(), std::string("failed"));
        LAPILLI_CHECK_EQ(step(answer, "verify"), std::string("succeeded"));
        LAPILLI_CHECK_EQ(step(answer, "record"), expected);
    }
}

LAPILLI_TEST("requests without a key or the needed fields start nothing") {
    Venue venue;
    LAPILLI_CHECK_EQ(venue.post("/checkin/finish", passkey_body(chain_id(1)), "").refused(), std::string("CHAIN_UNAUTHENTICATED"));
    LAPILLI_CHECK_EQ(venue.post("/checkin/finish", Json{{"ctx", ctx(chain_id(1))}}, venue.visitor).refused(), std::string("CHAIN_INVALID_ARGUMENT"));
    LAPILLI_CHECK_EQ(venue.post("/checkin/session", Json{{"ctx", ctx(chain_id(1))}}, venue.visitor).refused(), std::string("CHAIN_INVALID_ARGUMENT"));
    // 職員の資格では、来場者のチェーンは読めない。
    LAPILLI_CHECK_EQ(venue.post("/checkin/finish", passkey_body(chain_id(2)), venue.visitor).state(), std::string("succeeded"));
    const auto token = venue.staff.create("teacher-1");
    LAPILLI_CHECK_EQ(ask(*venue.app, "GET", "/api/chains/" + chain_id(2) + "/1?afterSeq=0", {}, {{"x-ostiarius-staff", token}}).refused(), std::string("CHAIN_NOT_FOUND"));
}

LAPILLI_TEST("a session check-in records the attendance even when the profile cannot be read") {
    for (const bool has_profile : {true, false}) {
        Venue venue;
        venue.has_profile = has_profile;
        const auto answer = venue.post("/checkin/session", session_body(chain_id(1)), venue.visitor);
        LAPILLI_CHECK_EQ(answer.state(), std::string("succeeded"));
        LAPILLI_CHECK_EQ(step(answer, "record"), std::string("succeeded"));
        LAPILLI_CHECK_EQ(step(answer, "profile"), has_profile ? std::string("succeeded") : std::string("failed:profile-unavailable:none"));
        LAPILLI_CHECK(answer.body.at("data").at("profile") == (has_profile ? Json{{"departmentName", "ゲーム"}, {"grade", 2}} : Json(nullptr)));
        LAPILLI_CHECK(answer.body.at("data").at("attendance").at("status") == Json("recorded"));
    }
    // チェーンに載らない小数の学年でも、出席は付く。
    Venue odd;
    odd.grade = 1.5;
    const auto fraction = odd.post("/checkin/session", session_body(chain_id(1)), odd.visitor);
    LAPILLI_CHECK_EQ(fraction.state(), std::string("succeeded"));
    LAPILLI_CHECK(fraction.body.at("data").at("profile").at("grade").is_null());
    // 見出しの token でも同じ。
    Venue venue;
    const auto answer = venue.post("/checkin/session", Json{{"ctx", ctx(chain_id(1))}}, venue.visitor, {{"authorization", std::string("Bearer ") + kVisitorToken}});
    LAPILLI_CHECK_EQ(answer.state(), std::string("succeeded"));
    venue.guests.stop();
    LAPILLI_CHECK_EQ(read_file(venue.dir.path / "guest.db").find(kVisitorToken), std::string::npos);
}

LAPILLI_TEST("a refused or unreachable Cernere makes no attestation") {
    for (const auto& [status, expected] : std::vector<std::pair<int, std::string>>{{401, "failed:identity-refused:none"}, {503, "failed:identity-unavailable:none"}}) {
        Venue venue;
        venue.outside.reply(kMe, status, Json::object());
        const auto answer = venue.post("/checkin/session", session_body(chain_id(1)), venue.visitor);
        LAPILLI_CHECK_EQ(answer.state(), std::string("failed"));
        LAPILLI_CHECK_EQ(step(answer, "identify"), expected);
        LAPILLI_CHECK_EQ(step(answer, "record").substr(0, 7), std::string("skipped"));
        LAPILLI_CHECK_EQ(venue.outside.calls(kAttend), 0);
        LAPILLI_CHECK(venue.db.list_verification_events().empty());
    }
}

LAPILLI_TEST("the chain key header is allowed only when the browser asks for it") {
    Venue venue;
    server::AppOptions options;
    options.cors_origins = {"https://pwa.example"};
    options.allowed_hosts = [] { return ostiarius::http_security::AllowedHosts{{"localhost"}, 17590, {}}; };
    server::App app(venue.turn, std::move(options));
    for (const bool asks : {true, false}) {
        server::Request request;
        request.method = "OPTIONS";
        request.target = "/checkin/finish";
        request.headers.add("host", "localhost:17590");
        request.headers.add("origin", "https://pwa.example");
        request.headers.add("access-control-request-headers", asks ? "content-type,x-ostiarius-chain-key" : "content-type");
        request.remote_address = "127.0.0.1";
        const auto answer = std::get<server::Response>(app.admit(request));
        LAPILLI_CHECK_EQ(answer.header("access-control-allow-headers").value_or(""),
                         std::string("content-type, authorization, x-ostiarius-nonce") + (asks ? ", x-ostiarius-chain-key" : ""));
    }
}
