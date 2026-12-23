// 段3の物差し: passkey assertion の検証が Node 版 (@simplewebauthn/server・passkey-checkin.ts) と同じ答えを出すこと。
// fixture は scripts/native/webauthn-fixtures.ts が Node 版から作る (CI で Node 版へ掛け直して確かめる)。
// OSTIARIUS_WEBAUTHN_FIXTURE で別の fixture (同じスクリプトの random) を指せる。
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#include "attestation/attestation.hpp"
#include "checkin/passkey_checkin.hpp"
#include "config/env.hpp"
#include "lapilli/crypto.hpp"
#include "lapilli/fs.hpp"
#include "lapilli/json.hpp"
#include "lapilli/test/check.hpp"
#include "webauthn/assertion.hpp"
#include "webauthn/authenticator_data.hpp"
#include "webauthn/base64.hpp"
#include "webauthn/cbor.hpp"

namespace wa = ostiarius::webauthn;
namespace checkin = ostiarius::checkin;
using lapilli::Json;

namespace {

constexpr std::int64_t kNow = 1797235200000;

const Json& fixture() {
    static const Json value = [] {
        const auto other = ostiarius::config::process_env()("OSTIARIUS_WEBAUTHN_FIXTURE");
        return lapilli::json::parse(lapilli::fs::read_file_or_throw(
            other ? *other : std::string(OSTIARIUS_NATIVE_FIXTURES "/webauthn.json"), 256u << 20),
                                    {256u << 20, 64u << 20, 256});
    }();
    return value;
}

std::string text(const Json& value, const char* key) { return value.at(key).get<std::string>(); }

std::string unhex(const std::string& value) { return *lapilli::crypto::from_hex(value); }

/** 節の全件を比べる。食い違いは 20 件まで書き出してから落とす。 */
void compare(const char* section, const std::function<Json(const Json&)>& answer) {
    if (!fixture().contains(section)) return;
    std::size_t bad = 0;
    for (const auto& c : fixture().at(section)) {
        const Json actual = answer(c.at("input"));
        const bool stricter = c.contains("stricter");
        if (stricter ? actual.contains("failure") && c.at("output").contains("newCounter") : actual == c.at("output")) continue;
        if (++bad <= 20) {
            std::fprintf(stderr, "  %s %s\n    input  %.600s\n    node   %s\n    native %s\n", section, c.value("name", "").c_str(),
                         c.at("input").dump().c_str(), c.at("output").dump().c_str(), actual.dump().c_str());
        }
    }
    LAPILLI_CHECK_EQ(bad, std::size_t{0});
}

const Json kError = {{"error", true}};

ostiarius::attestation::GatewayKey gateway_key() {
    const auto value = lapilli::json::parse(lapilli::fs::read_file_or_throw(OSTIARIUS_NATIVE_FIXTURES "/attestation.json", 1 << 20));
    return ostiarius::attestation::GatewayKey::from_private_pem(text(value, "privateKeyPem"));
}

void seed(ostiarius::store::Store& db, const Json& credentials) {
    for (const auto& c : credentials) {
        db.upsert_credential({text(c, "userId"), text(c, "credentialId"), text(c, "publicKey"), c.at("counter").get<std::int64_t>(),
                              c.at("transports").get<std::vector<std::string>>(), {}});
    }
}

/** 使い終わったら消える作業用のディレクトリ (Store は WAL を使うのでファイルが要る)。 */
struct TempDir {
    std::filesystem::path path = std::filesystem::temp_directory_path() / ("ostiarius-webauthn-" + lapilli::crypto::random_hex(8));
    TempDir() { std::filesystem::create_directories(path); }
    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;
    ~TempDir() {
        std::error_code ignored;
        std::filesystem::remove_all(path, ignored);
    }
};

/** 止めた時計で動く begin / finish 一式。 */
struct Harness {
    std::int64_t now = kNow;
    TempDir dir;
    ostiarius::store::Store db = ostiarius::store::Store::open(dir.path / "ostiarius.db", [this] { return now; });
    ostiarius::http_security::ChallengeStore challenges{120'000, [this] { return now; }};

    checkin::PasskeyCheckinDeps deps(checkin::AttendanceSender sender = {}) {
        return {db, challenges, "lan-test-1", "room-101", "cernere.example.test", "https://pwa.example.test", gateway_key(),
                std::move(sender), [this] { return now; }};
    }
};

const Json& finish_case(const std::string& name) {
    for (const auto& c : fixture().at("finish")) {
        if (c.value("name", "") == name) return c;
    }
    throw std::runtime_error("fixture に無い: " + name);
}

} // namespace

LAPILLI_TEST("base64 decoders match Buffer.from and @hexagon/base64") {
    compare("base64", [](const Json& input) {
        const auto value = input.get<std::string>();
        // U+0100 以上 (UTF-8 の先頭バイトが 0xC4 以上) の文字があると Node の版で答えが変わるので、正解は null。
        const bool is_version_dependent = std::any_of(value.begin(), value.end(), [](char ch) {
            return static_cast<unsigned char>(ch) >= 0xC4;
        });
        return Json{{"node", is_version_dependent ? Json(nullptr) : Json(lapilli::crypto::to_hex(wa::node_base64_decode(value)))},
                    {"hexagon", lapilli::crypto::to_hex(wa::hexagon_base64url_decode(value))},
                    {"valid", wa::is_base64url(value)}};
    });
}

LAPILLI_TEST("base64 decoder skips characters outside the alphabet, as current Node does") {
    LAPILLI_CHECK(wa::node_base64_decode("\xE3\x81\x82QU\xF0\x9F\x98\x80JD") == "ABC");
    LAPILLI_CHECK(wa::node_base64_decode("Q\xC3\xA9U!J\nD=QUJD") == "ABC");
}

LAPILLI_TEST("CBOR decode and re-encode match tiny-cbor") {
    compare("cbor", [](const Json& input) {
        try {
            const auto value = wa::cbor::decode_first(unhex(input.get<std::string>()));
            return Json{{"encoded", lapilli::crypto::to_hex(wa::cbor::encode(value))}};
        } catch (const wa::cbor::CborError&) {
            return kError;
        }
    });
}

LAPILLI_TEST("CBOR input is bounded") {
    // Node 版には無い上限。深い入れ子と大きすぎる入力は読まない。
    LAPILLI_CHECK(!wa::cbor::decode_first(std::string(16, '\x81') + '\x01').items.empty());
    LAPILLI_CHECK_THROWS_AS(wa::cbor::decode_first(std::string(17, '\x81') + '\x01'), wa::cbor::CborError);
    LAPILLI_CHECK_THROWS_AS(wa::cbor::decode_first(std::string(60'000, '\xc1')), wa::cbor::CborError);
    LAPILLI_CHECK_THROWS_AS(wa::cbor::decode_first(std::string(65 * 1024, '\x01')), wa::cbor::CborError);
    LAPILLI_CHECK_THROWS_AS(wa::cbor::decode_first("\x99\x20\x00" + std::string(8192, '\x01')), wa::cbor::CborError);
}

LAPILLI_TEST("parse_authenticator_data matches parseAuthenticatorData") {
    compare("authenticatorData", [](const Json& input) {
        try {
            const auto data = wa::parse_authenticator_data(unhex(input.get<std::string>()));
            return Json{{"up", data.user_present}, {"uv", data.user_verified}, {"be", data.backup_eligible},
                        {"bs", data.backed_up}, {"counter", data.counter}};
        } catch (const wa::AuthenticatorDataError&) {
            return kError;
        }
    });
}

LAPILLI_TEST("verify_assertion matches verifyAuthenticationResponse, reason included") {
    compare("assertions", [](const Json& input) {
        const auto result = wa::verify_assertion(input.at("response"), {text(input, "challenge"), text(input, "origin"), text(input, "rpId")},
                                                 {wa::node_base64_decode(text(input, "publicKey")), input.at("counter").get<std::int64_t>()});
        if (result.ok()) return Json{{"newCounter", result.new_counter}};
        const bool crypto = result.failure == wa::AssertionFailure::public_key || result.failure == wa::AssertionFailure::signature;
        return Json{{"failure", crypto ? std::string("crypto") : std::string(wa::to_string(result.failure))}};
    });
}

LAPILLI_TEST("finish answers and leaves the same state as /checkin/finish") {
    compare("finish", [](const Json& input) {
        Harness h;
        seed(h.db, input.at("credentials"));
        for (const auto& challenge : input.at("challenges")) h.challenges.put(challenge.get<std::string>());
        checkin::AttendanceSender sender;
        if (input.contains("attendance")) {
            sender = [&](const std::string&) {
                const Json& a = input.at("attendance");
                checkin::AttendanceDelivery out;
                out.recorded = text(a, "status") == "recorded";
                out.attendance_id = a.value("attendanceId", "");
                if (out.recorded && !a.at("matchedReservation").is_null()) out.matched_reservation = text(a, "matchedReservation");
                out.code = a.value("code", "");
                return out;
            };
        }
        checkin::PasskeyCheckinService service(h.deps(sender));
        const auto response = service.finish(lapilli::json::try_parse(text(input, "body")));
        Json counters = Json::array();
        std::vector<std::string> ids;
        for (const auto& c : input.at("credentials")) ids.push_back(text(c, "credentialId"));
        std::sort(ids.begin(), ids.end());
        for (const auto& id : ids) counters.push_back(h.db.get_credential(id)->counter);
        Json remaining = Json::array();
        for (const auto& challenge : input.at("challenges")) remaining.push_back(h.challenges.consume(challenge.get<std::string>()));
        Json events = Json::array();
        for (const auto& e : h.db.list_verification_events()) {
            events.push_back(Json{{"at", e.at}, {"kind", e.kind}, {"method", e.method ? Json(*e.method) : Json()}, {"outcome", e.outcome},
                                  {"subject_user", e.subject_user ? Json(*e.subject_user) : Json()},
                                  {"session_id", e.session_id ? Json(*e.session_id) : Json()}});
        }
        return Json{{"status", response.status}, {"body", response.body}, {"counters", counters}, {"remaining", remaining}, {"events", events}};
    });
}

LAPILLI_TEST("begin answers the same options as /checkin/begin") {
    compare("begin", [](const Json& input) {
        Harness h;
        seed(h.db, input);
        checkin::PasskeyCheckinService service(h.deps());
        auto response = service.begin();
        if (response.body.contains("challenge")) {
            const auto challenge = text(response.body, "challenge");
            LAPILLI_CHECK_EQ(challenge.size(), std::size_t{43});
            LAPILLI_CHECK(h.challenges.consume(challenge));
            response.body["challenge"] = "*";
        }
        return Json{{"status", response.status}, {"body", lapilli::json::stringify(response.body)}};
    });
}

LAPILLI_TEST("begin prefers hybrid transports and refuses a malformed credential id") {
    if (!fixture().contains("begin")) return;
    Harness h;
    h.db.upsert_credential({"u", "AAAA", "AA==", 0, {"internal"}, {}});
    checkin::PasskeyCheckinService service(h.deps());
    const auto body = service.begin(std::nullopt, true).body;
    LAPILLI_CHECK_EQ(lapilli::json::stringify(body.at("allowCredentials")),
                     std::string(R"([{"id":"AAAA","transports":["hybrid"],"type":"public-key"}])"));
    LAPILLI_CHECK_EQ(lapilli::json::stringify(body.at("hints")), std::string(R"(["hybrid"])"));
    h.db.upsert_credential({"u", "A+/A", "AA==", 0, {}, {}});
    LAPILLI_CHECK_THROWS_AS(service.begin(), checkin::CredentialIdError);
}

namespace {

/** begin が返した challenge に差し替えた、受理される assertion は作れない (鍵は fixture の中に無い) ので、
 *  結び付けは fixture の challenge を begin と同じ手順で積んで確かめる。 */
struct Bound {
    Harness h;
    std::vector<std::string> issued;
    std::vector<std::string> verified;
    Json input = finish_case("ok").at("input");
    std::optional<Json> body = lapilli::json::parse(text(input, "body"));

    Bound() {
        seed(h.db, input.at("credentials"));
        h.challenges.put(input.at("challenges").at(0).get<std::string>());
    }
    checkin::PasskeyCheckinService service() {
        return checkin::PasskeyCheckinService(h.deps(), [this](const std::string& id) { issued.push_back(id); },
                                              [this](const std::string& id) { verified.push_back(id); });
    }
};

} // namespace

LAPILLI_TEST("finish checks the expected session and the caller's session state") {
    if (!fixture().contains("finish")) return;
    {
        Bound b;
        auto service = b.service();
        const auto response = service.finish(b.body, std::string("session-1"));
        LAPILLI_CHECK_EQ(response.status, 400);
        LAPILLI_CHECK_EQ(lapilli::json::stringify(response.body), std::string(R"({"error":"challenge_mismatch"})"));
        LAPILLI_CHECK(b.verified.empty() && b.h.db.list_verification_events().empty());
    }
    {
        Bound b;
        auto service = b.service();
        const auto response = service.finish(b.body, std::nullopt, [] { return false; });
        LAPILLI_CHECK_EQ(response.status, 410);
        LAPILLI_CHECK_EQ(lapilli::json::stringify(response.body), std::string(R"({"error":"session_closed"})"));
        LAPILLI_CHECK(b.verified.empty() && b.h.db.list_verification_events().empty());
    }
    {
        Bound b;
        auto service = b.service();
        LAPILLI_CHECK_EQ(service.finish(b.body, std::nullopt, [] { return true; }).status, 200);
        LAPILLI_CHECK_EQ(b.verified.size(), std::size_t{1});
        LAPILLI_CHECK_EQ(b.verified.at(0), std::string("user-42"));
        LAPILLI_CHECK(b.issued.empty());
        // 同じ assertion の使い回しは challenge が無いので落ちる。
        LAPILLI_CHECK_EQ(service.finish(b.body).status, 400);
    }
}
