// Domain: face-verification
// 段4 の後半と段5: 顔照合・登録・現地確認・会場登録・Cocoiru・Cernere や Aedilis との連携のうち、実際の要求で比べる試験 (scripts/native/parity) では
// 確かめにくいもの (期限・同時の要求・サブネットの判定・契約)。応答そのものは parity が Node 版と比べる。
#include <atomic>
#include <chrono>
#include <cmath>
#include <future>
#include <map>
#include <string>
#include <thread>
#include <vector>

#include "cernere/attestation_submit.hpp"
#include "cernere/composite.hpp"
#include "cernere/consent_outbox.hpp"
#include "cernere/credential_sync.hpp"
#include "cernere/profile_client.hpp"
#include "checkin/attendance_outbox.hpp"
#include "checkin/gateway_registration.hpp"
#include "face/challenge.hpp"
#include "face/enrollment_session.hpp"
#include "face/sidecar_client.hpp"
#include "face/staff_session.hpp"
#include "http_security/venue_lan.hpp"
#include "lapilli/crypto.hpp"
#include "lapilli/test/check.hpp"
#include "onsite_mfa/completion.hpp"
#include "portus/socket.hpp"
#include "server/form.hpp"
#include "server/stoppable_wait.hpp"
#include "temp_dir.hpp"
#include "venue_registration/issue.hpp"

namespace {

using namespace std::chrono_literals;
using lapilli::Json;
namespace att = ostiarius::attestation;
namespace cernere = ostiarius::cernere;
namespace checkin = ostiarius::checkin;
namespace face = ostiarius::face;
namespace mfa = ostiarius::onsite_mfa;
namespace sec = ostiarius::http_security;
namespace server = ostiarius::server;
namespace store = ostiarius::store;
namespace venue = ostiarius::venue_registration;

portus::FetchResponse answer(int status, const Json& body) {
    portus::FetchResponse out;
    out.status = status;
    out.body = lapilli::json::stringify(body);
    return out;
}

/** 手で進める時計。 */
struct TestClock {
    std::int64_t now = 1'800'000'000'000;
    sec::Clock read() {
        return [this] { return now; };
    }
};

struct Database {
    TestClock clock;
    ostiarius::test::TempDir dir;
    store::Store db = store::Store::open(dir.path / "ostiarius.db", clock.read());
};

std::string embedding_text(float value) {
    const std::vector<float> values(512, value);
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): float の並びをそのままのバイト列で渡す (§C2.5)
    return lapilli::crypto::base64_encode(std::string_view(reinterpret_cast<const char*>(values.data()), values.size() * sizeof(float)));
}

bool on_venue(std::string remote, std::string local, bool forwarded = false, std::string name = "venue") {
    const auto interfaces = [] {
        return std::vector<ostiarius::net::InterfaceAddress>{
            {"lo", "127.0.0.1", true, true, 8},          {"venue", "192.168.10.1", true, false, 23}, {"venue", "fd00:1::1", false, false, 64},
            {"vpn", "10.8.0.1", true, false, 24},        {"point", "10.9.0.1", true, false, 32},     {"broken", "10.7.0.1", true, false, 0},
        };
    };
    return sec::is_on_venue_lan({forwarded, std::move(remote), std::move(local)}, name, interfaces);
}

} // namespace

LAPILLI_TEST("a venue connection arrives on the chosen interface from its own subnet") {
    LAPILLI_CHECK(on_venue("192.168.11.200", "192.168.10.1"));
    LAPILLI_CHECK(!on_venue("192.168.12.1", "192.168.10.1"));
    LAPILLI_CHECK(on_venue("::ffff:192.168.10.9", "::FFFF:192.168.10.1"));
    LAPILLI_CHECK(!on_venue("192.168.10.9", "192.168.10.1", true));
    LAPILLI_CHECK(!on_venue("10.8.0.2", "10.8.0.1"));
    LAPILLI_CHECK(on_venue("10.8.0.2", "10.8.0.1", false, "vpn"));
    LAPILLI_CHECK(!on_venue("127.0.0.1", "127.0.0.1", false, "lo"));
    LAPILLI_CHECK(on_venue("10.9.0.1", "10.9.0.1", false, "point"));
    LAPILLI_CHECK(!on_venue("10.9.0.2", "10.9.0.1", false, "point"));
    LAPILLI_CHECK(!on_venue("10.7.0.1", "10.7.0.1", false, "broken"));
    LAPILLI_CHECK(on_venue("fd00:1::2%eth0", "fd00:1::1"));
    LAPILLI_CHECK(!on_venue("fd00:2::2", "fd00:1::1"));
    LAPILLI_CHECK(!on_venue("192.168.10.9", "fd00:1::1"));
    LAPILLI_CHECK(!on_venue("8.8.8.8", "192.168.10.1"));
    LAPILLI_CHECK(!on_venue("192.168.10.9", ""));
    LAPILLI_CHECK(!sec::is_on_venue_lan({false, "192.168.10.9", std::nullopt}, "venue"));
}

LAPILLI_TEST("a face challenge needs the movement and then the front") {
    using enum face::ChallengeKind;
    LAPILLI_CHECK(face::challenge_from(0) == blink && face::challenge_from(0.25) == turn_left);
    LAPILLI_CHECK(face::challenge_from(0.5) == turn_right && face::challenge_from(0.999) == nod && face::challenge_from(1) == nod);
    const face::FaceSignals front;
    struct Case {
        face::ChallengeKind kind;
        face::FaceSignals edge;
        face::FaceSignals moved;
        face::FaceSignals almost_front;
    };
    const std::vector<Case> cases = {
        {blink, {0.5, 1, 0, 0}, {0.51, 0.9, 0, 0}, {0.2, 0.3, 0, 0}},
        {turn_left, {0, 0, -15, 0}, {0, 0, -15.1, 0}, {0, 0, 5, 0}},
        {turn_right, {0, 0, 15, 0}, {0, 0, 15.1, 0}, {0, 0, -5, 0}},
        {nod, {0, 0, 0, -12}, {0, 0, 0, -12.1}, {0, 0, 0, -5}},
    };
    for (const auto& item : cases) {
        LAPILLI_CHECK(!face::has_moved(item.kind, false, item.edge));
        LAPILLI_CHECK(face::has_moved(item.kind, false, item.moved));
        LAPILLI_CHECK(face::has_moved(item.kind, true, front));
        LAPILLI_CHECK(!face::is_challenge_complete(item.kind, false, front));
        LAPILLI_CHECK(!face::is_challenge_complete(item.kind, true, item.almost_front));
        LAPILLI_CHECK(face::is_challenge_complete(item.kind, true, front));
    }
}

LAPILLI_TEST("staff and enrollment sessions end after ten minutes") {
    TestClock clock;
    face::StaffSessionStore staff(clock.read());
    const auto token = staff.create("staff-1");
    face::EnrollmentSessionStore enrollment(10 * 60'000, clock.read());
    const auto id = enrollment.start("student-1", "staff-1", "student-token", "policy-1");
    LAPILLI_CHECK(!enrollment.add(id, embedding_text(1), 1));
    LAPILLI_CHECK(enrollment.consent(id, "consent-1"));
    LAPILLI_CHECK(!enrollment.get(id)->student_access_token);
    LAPILLI_CHECK(enrollment.add(id, embedding_text(1), 1));
    clock.now += 10 * 60'000 - 1;
    LAPILLI_CHECK_EQ(staff.get(token).value_or(""), std::string("staff-1"));
    LAPILLI_CHECK(enrollment.get(id) != nullptr);
    clock.now += 1;
    LAPILLI_CHECK(!staff.get(token));
    LAPILLI_CHECK(enrollment.get(id) == nullptr);
    LAPILLI_CHECK(!enrollment.consent(id, "consent-1"));
}

LAPILLI_TEST("the averaged embedding needs six shots and has length one") {
    std::vector<std::vector<float>> shots(5, std::vector<float>(512, 0.25F));
    LAPILLI_CHECK(!face::average_embedding(shots));
    shots.emplace_back(512, 0.75F);
    const auto average = face::average_embedding(shots);
    double norm = 0;
    for (const float value : *average) norm += static_cast<double>(value) * value;
    LAPILLI_CHECK(std::abs(norm - 1) < 1e-6);
    LAPILLI_CHECK(!face::average_embedding(std::vector<std::vector<float>>(6, std::vector<float>(512, 0.0F))));
}

LAPILLI_TEST("concurrent callers share one service token login") {
    TestClock clock;
    server::Turn turn;
    std::atomic<int> logins = 0;
    std::promise<void> release;
    const auto released = release.get_future().share();
    const server::Fetch fetch = [&](const std::string&, const portus::FetchRequest&) {
        const server::Turn::Release waiting(turn);
        ++logins;
        released.wait();
        return answer(200, {{"accessToken", "token-" + std::to_string(logins.load())}, {"expiresIn", 3600}});
    };
    const auto provider = cernere::make_service_token_provider({"http://cernere.test/", "id", "secret"}, fetch, turn, clock.read());
    std::vector<std::future<std::string>> callers;
    for (int i = 0; i < 4; ++i) {
        callers.push_back(std::async(std::launch::async, [&] {
            const server::Turn::Hold hold(turn);
            return provider();
        }));
    }
    while (logins == 0) std::this_thread::sleep_for(1ms);
    std::this_thread::sleep_for(20ms);
    release.set_value();
    for (auto& caller : callers) LAPILLI_CHECK_EQ(caller.get(), std::string("token-1"));
    LAPILLI_CHECK_EQ(logins.load(), 1);
    const server::Turn::Hold hold(turn);
    clock.now += 3'539'999;
    LAPILLI_CHECK_EQ(provider(), std::string("token-1"));
    clock.now += 1;
    LAPILLI_CHECK_EQ(provider(), std::string("token-2"));
}

LAPILLI_TEST("a failed login reaches every waiting caller and the next call tries again") {
    server::Turn turn;
    const server::Turn::Hold hold(turn);
    int status = 500;
    const auto provider = cernere::make_service_token_provider(
        {"http://cernere.test", "id", "secret"},
        [&](const std::string&, const portus::FetchRequest&) { return answer(status, {{"accessToken", "token"}}); }, turn);
    LAPILLI_CHECK_THROWS_AS(provider(), cernere::ServiceTokenError);
    status = 200;
    LAPILLI_CHECK_EQ(provider(), std::string("token"));
}

LAPILLI_TEST("outbox rows are resent to their own target until they arrive") {
    Database env;
    const auto key = att::GatewayKey::generate();
    att::SignableAttestation payload{"student-1", "place", "lan", "nonce", env.clock.now, "face", "high", "attendance"};
    const auto undelivered = [](const std::string&) { return checkin::AttendanceDelivery{}; };
    LAPILLI_CHECK(!checkin::deliver_attestation(env.db, undelivered, att::sign_attestation(payload, key)));
    payload.purpose = "mfa";
    LAPILLI_CHECK(!checkin::deliver_attestation(env.db, undelivered, att::sign_attestation(payload, key)));
    LAPILLI_CHECK_EQ(env.db.count_outbox(), std::int64_t{1});
    env.db.enqueue_outbox(std::string(checkin::kAttestationTarget), "not json");
    cernere::enqueue_consent_revocation(env.db, {"student-1", "staff-1"});
    env.db.enqueue_outbox(std::string(cernere::kConsentRevokeTarget), "{}");

    int status = 500;
    std::map<std::string, int> sent;
    const server::Fetch fetch = [&](const std::string& url, const portus::FetchRequest&) {
        ++sent[url];
        return answer(status, Json::object());
    };
    const cernere::ConsentClient consent("http://cernere.test", cernere::identity_over_http("http://cernere.test", cernere::static_service_token_provider("token"), fetch), "place", fetch);
    const auto retry = [&] {
        checkin::retry_attendance_outbox(env.db, "http://aedilis.test", "token", fetch);
        cernere::retry_consent_revocations(env.db, consent);
    };
    retry();
    LAPILLI_CHECK_EQ(env.db.count_outbox(), std::int64_t{2});
    status = 200;
    retry();
    LAPILLI_CHECK_EQ(env.db.count_outbox(), std::int64_t{2});
    env.clock.now += 24 * 60 * 60'000;
    retry();
    LAPILLI_CHECK_EQ(env.db.count_outbox(), std::int64_t{0});
    LAPILLI_CHECK_EQ(sent["http://aedilis.test/api/checkin/gateway-verify"], 2);
    LAPILLI_CHECK_EQ(sent["http://cernere.test/api/identity/face-consent/revoke"], 2);
}

LAPILLI_TEST("the sync runs at once, keeps the cache when Cernere fails, and stops") {
    Database env;
    std::atomic<int> runs = 0;
    int status = 200;
    const cernere::CredentialSyncOptions options{
        env.db,
        cernere::identity_over_http("http://cernere.test", cernere::static_service_token_provider("token"), [&](const std::string&, const portus::FetchRequest&) {
            return answer(status, {{"credentials", Json::array({Json{{"userId", "u"}, {"credentialId", "c"}, {"publicKey", "k"}, {"counter", 3}},
                                                                Json{{"userId", "u"}}, Json(nullptr)})}});
        }),
        "place", [](const std::string&) {}};
    {
        const auto job = cernere::start_cernere_sync({24.0 * 60 * 60 * 1000, [&] {
            cernere::sync_credentials(options);
            ++runs;
        }});
        while (runs == 0) std::this_thread::sleep_for(1ms);
    }
    LAPILLI_CHECK_EQ(runs.load(), 1);
    LAPILLI_CHECK_EQ(env.db.count_credentials(), std::int64_t{1});
    status = 503;
    LAPILLI_CHECK_EQ(cernere::sync_credentials(options), std::int64_t{-1});
    LAPILLI_CHECK_EQ(env.db.get_credential("c")->counter, std::int64_t{3});
}

LAPILLI_TEST("only this venue's passkeys are kept, and nothing is removed unless Cernere says the list is complete") {
    Database env;
    std::string url;
    std::string log;
    Json body;
    const cernere::CredentialSyncOptions options{
        env.db,
        cernere::identity_over_http("http://cernere.test", cernere::static_service_token_provider("token"), [&](const std::string& requested, const portus::FetchRequest&) {
            url = requested;
            return answer(200, body);
        }),
        "place", [&](const std::string& line) { log += line + "\n"; }};
    const auto row = [](const std::string& id, Json facilities = Json::array({"place"}), int counter = 0) {
        return Json{{"userId", "user-" + id}, {"credentialId", id}, {"publicKey", "k"}, {"counter", counter}, {"facilityIds", std::move(facilities)}};
    };
    const auto sync = [&](Json next) {
        body = std::move(next);
        log.clear();
        cernere::sync_credentials(options);
        std::string ids;
        for (const char* id : {"a", "b", "c", "other"}) ids += env.db.get_credential(id) ? std::string(id) + " " : "";
        return ids;
    };
    // Node 版の Cernere: 印が無いので足すだけ。よその会場の行は取り込まない。
    LAPILLI_CHECK_EQ(sync({{"credentials", Json::array({row("a", Json::array({"place"}), 7), row("b"), row("other", Json::array({"elsewhere"})), row("other", Json::array())})}}), std::string("a b "));
    LAPILLI_CHECK_EQ(url, std::string("http://cernere.test/api/auth/passkey/export?facilityId=place"));
    LAPILLI_CHECK_EQ(sync({{"credentials", Json::array({row("c")})}}), std::string("a b c "));
    LAPILLI_CHECK(log.find("removed") == std::string::npos);

    // C++ 版の Cernere: 応答に無い行を消す。残る行の counter は後退しない。
    const auto complete = [](Json rows) { return Json{{"facilityId", "place"}, {"credentials", std::move(rows)}}; };
    LAPILLI_CHECK_EQ(sync(complete(Json::array({row("a"), row("c")}))), std::string("a c "));
    LAPILLI_CHECK_EQ(env.db.get_credential("a")->counter, std::int64_t{7});
    LAPILLI_CHECK(log.find("upserted 2, removed 1 (cache total=2)") != std::string::npos);

    // 0 件・読めない行・別の会場の応答では、1 件も消さない。
    LAPILLI_CHECK_EQ(sync(complete(Json::array())), std::string("a c "));
    LAPILLI_CHECK(log.find("所属者が 0 件") != std::string::npos);
    LAPILLI_CHECK_EQ(sync(complete(Json::array({row("other", Json::array({"elsewhere"}))}))), std::string("a c "));
    LAPILLI_CHECK_EQ(sync(complete(Json::array({row("b"), Json{{"userId", "u"}}}))), std::string("a b c "));
    LAPILLI_CHECK(log.find("読めない行") != std::string::npos);
    LAPILLI_CHECK_EQ(sync({{"facilityId", "elsewhere"}, {"credentials", Json::array({row("other")})}}), std::string("a b c "));
    LAPILLI_CHECK(log.find("別の会場の応答") != std::string::npos);

    // 控えが空なら、0 件は警告にしない。
    Database fresh;
    log.clear();
    body = complete(Json::array());
    const cernere::CredentialSyncOptions first{fresh.db, options.call, options.facility_id, options.log};
    LAPILLI_CHECK_EQ(cernere::sync_credentials(first), std::int64_t{0});
    LAPILLI_CHECK(log.find("警告") == std::string::npos);
}

LAPILLI_TEST("an onsite MFA session is used once and expires after five minutes") {
    TestClock clock;
    mfa::SessionStore sessions(mfa::kSessionTtlMs, clock.read());
    const auto key = att::GatewayKey::generate();
    std::vector<std::string> urls;
    const cernere::SubmitOptions submit{"http://cernere.test", cernere::static_service_token_provider("token"),
                                        [&](const std::string& url, const portus::FetchRequest&) {
                                            urls.push_back(url);
                                            return answer(409, {{"error", "nonce_used"}});
                                        }};
    const mfa::CompletionDeps deps{sessions, key, "lan", "place",
                                   [&](const std::string& token) { return cernere::submit_onsite_mfa_attestation(submit, token); }};
    const auto first = std::get<mfa::Opened>(mfa::open_onsite_mfa_session(sessions, "nonce-1"));
    LAPILLI_CHECK(std::get<mfa::OpenRefusal>(mfa::open_onsite_mfa_session(sessions, "nonce-2")) == mfa::OpenRefusal::kiosk_busy);
    LAPILLI_CHECK_EQ(mfa::complete_onsite_mfa(deps, first.session_id, {"student-1", "passkey", "medium"})->error.value_or(""), std::string("nonce_used"));
    LAPILLI_CHECK(!mfa::complete_onsite_mfa(deps, first.session_id, {"student-1", "passkey", "medium"}));
    LAPILLI_CHECK_EQ(urls.size(), std::size_t{1});

    const auto second = std::get<mfa::Opened>(mfa::open_onsite_mfa_session(sessions, "nonce-2"));
    clock.now += mfa::kSessionTtlMs;
    LAPILLI_CHECK_EQ(sessions.view(second.session_id)->state, std::string("expired"));
    LAPILLI_CHECK(!mfa::complete_onsite_mfa(deps, second.session_id, {"student-1", "face", "high"}));
    LAPILLI_CHECK(std::get<mfa::OpenRefusal>(mfa::open_onsite_mfa_session(sessions, "nonce-2")) == mfa::OpenRefusal::nonce_reused);
    LAPILLI_CHECK(std::holds_alternative<mfa::Opened>(mfa::open_onsite_mfa_session(sessions, "nonce-3")));
    clock.now += mfa::kSessionTtlMs;
    LAPILLI_CHECK(!sessions.view(second.session_id));
}

LAPILLI_TEST("a venue registration nonce is signed once within ten minutes") {
    TestClock clock;
    venue::NonceLedger nonces(clock.read());
    const auto key = att::GatewayKey::generate();
    const cernere::SubmitOptions submit{"http://cernere.test", cernere::static_service_token_provider("token"),
                                        [](const std::string&, const portus::FetchRequest&) { return answer(200, {{"accepted", true}}); }};
    const venue::IssueDeps deps{nonces, key, "lan", "place",
                                [&](const std::string& token) { return cernere::submit_venue_registration_attestation(submit, token); }};
    LAPILLI_CHECK(!venue::issue_venue_registration(deps, "nonce-1"));
    clock.now += 10 * 60'000 - 1;
    LAPILLI_CHECK_EQ(venue::issue_venue_registration(deps, "nonce-1").value_or(""), std::string("nonce_reused"));
    clock.now += 1;
    LAPILLI_CHECK(!venue::issue_venue_registration(deps, "nonce-1"));
}

LAPILLI_TEST("ISO times are read as Date.parse reads them") {
    LAPILLI_CHECK_EQ(cernere::parse_iso_time("1970-01-01T00:00:00.000Z").value_or(-1), std::int64_t{0});
    LAPILLI_CHECK_EQ(cernere::parse_iso_time("2026-12-24T01:02:03.456Z").value_or(-1), std::int64_t{1798074123456});
    LAPILLI_CHECK_EQ(cernere::parse_iso_time("2026-12-24T10:02:03.4567+09:00").value_or(-1), std::int64_t{1798074123456});
    LAPILLI_CHECK_EQ(cernere::parse_iso_time("2028-02-29T23:59Z").value_or(-1), std::int64_t{1835481540000});
    for (const char* text : {"", "soon", "2026-12-24", "2026-02-29T00:00:00Z", "2026-12-24T24:00:01Z", "2026-12-24T01:02:03", "2026-12-24T01:02:03Zx", "2026-12-24T01:02:03.Z"}) {
        LAPILLI_CHECK(!cernere::parse_iso_time(text));
    }
}

LAPILLI_TEST("the composite authority must be https or loopback") {
    server::Turn turn;
    const auto make = [&](const std::string& url) { return cernere::Composite({url, "ostiarius", "id", "secret"}, {}, turn); };
    make("https://cernere.example");
    make("http://127.0.0.1:8080");
    for (const char* url : {"http://cernere.example", "https://user:pass@cernere.example", "https://cernere.example/path", "ws://localhost", "x"}) {
        LAPILLI_CHECK_THROWS_AS(make(url), cernere::CompositeError);
    }
}

LAPILLI_TEST("the profile client stops at any point of connecting") {
    // 接続は受けるが、ハンドシェイクに答えない相手。
    const auto silent = portus::listen_tcp("127.0.0.1", 0);
    server::Turn turn;
    std::atomic<int> logins = 0;
    const auto client = [&](int status) {
        return std::make_unique<cernere::ProfileClient>(
            cernere::ProfileClientConfig{
                .cernere_base_url = "http://127.0.0.1:" + std::to_string(silent.port), .client_id = "id", .client_secret = "secret"},
            [&logins, status](const std::string&, const portus::FetchRequest&) {
                ++logins;
                return answer(status, {{"accessToken", "token"}});
            },
            turn, [](const std::string&) {});
    };
    const auto started = std::chrono::steady_clock::now();
    client(200).reset();
    for (const int status : {200, 503}) {
        logins = 0;
        const auto running = client(status);
        while (logins == 0) std::this_thread::sleep_for(1ms);
        std::this_thread::sleep_for(20ms);
        const server::Turn::Hold hold(turn);
        LAPILLI_CHECK_THROWS_AS(running->get("user-1"), std::runtime_error);
    }
    LAPILLI_CHECK(std::chrono::steady_clock::now() - started < 4s);
    portus::close_socket(silent.fd);
}

LAPILLI_TEST("the gateway key is registered until the wait is cut short") {
    std::vector<std::string> bodies;
    int waits = 0;
    const checkin::RegistrationHooks hooks{[&](const std::string&, const portus::FetchRequest& request) -> portus::FetchResponse {
                                               bodies.push_back(request.body);
                                               throw portus::FetchError("no route");
                                           },
                                           [](const std::string&) {}, [&] { return ++waits < 2; }, 5'000};
    LAPILLI_CHECK(!checkin::register_gateway_key({"http://aedilis.test", "token", "lan", "place", "pem", "label", 4}, hooks));
    LAPILLI_CHECK_EQ(bodies.size(), std::size_t{2});
}

LAPILLI_TEST("the gateway key is registered only when the place or the key changed") {
    const auto run = [](int listed, const Json& items, int registered = 200) {
        std::vector<std::string> sent;
        const checkin::RegistrationHooks hooks{[&](const std::string& url, const portus::FetchRequest& request) {
                                                   LAPILLI_CHECK_EQ(url, std::string("http://aedilis.test/api/admin/gateways"));
                                                   LAPILLI_CHECK_EQ(request.headers.front().second, std::string("Bearer token"));
                                                   sent.push_back(request.method + request.body);
                                                   return request.method == "POST" ? answer(registered, Json::object()) : answer(listed, Json{{"items", items}});
                                               },
                                               [](const std::string&) {}, [] { return false; }, 5'000};
        sent.push_back(checkin::register_gateway_key({"http://aedilis.test", "token", "lan", "place", "pem\n", "label", 4}, hooks) ? "ok" : "failed");
        return sent;
    };
    const auto row = [](const char* lan, const char* place, const char* pem) { return Json{{"lan_id", lan}, {"facility_id", place}, {"public_key_pem", pem}}; };
    const std::string body = R"(POST{"lanId":"lan","publicKeyPem":"pem\n","facilityId":"place","label":"label"})";
    const std::vector<std::string> skipped{"GET", "ok"}, registered{"GET", body, "ok"};
    LAPILLI_CHECK(run(200, Json::array({row("other", "place", "pem"), row("lan", "place", "pem")})) == skipped);
    for (const auto& items : {Json::array(), Json::array({row("lan", "place", "old")}), Json::array({row("lan", "moved", "pem")}), Json(nullptr), Json::array({1, nullptr})}) {
        LAPILLI_CHECK(run(200, items) == registered);
    }
    LAPILLI_CHECK(run(404, Json::array()) == registered);
    LAPILLI_CHECK((run(403, Json::array()) == std::vector<std::string>{"GET", "failed"}));
    LAPILLI_CHECK((run(503, Json::array()) == std::vector<std::string>{"GET", "failed"}));
    LAPILLI_CHECK((run(200, Json::array(), 503) == std::vector<std::string>{"GET", body, "failed"}));
}

LAPILLI_TEST("a stoppable wait ends early when stopped") {
    std::stop_source stop;
    LAPILLI_CHECK(server::wait_unless_stopped(stop.get_token(), 1ms));
    auto waiting = std::async(std::launch::async, [&] { return server::wait_unless_stopped(stop.get_token(), 60s); });
    stop.request_stop();
    LAPILLI_CHECK(!waiting.get());
    LAPILLI_CHECK(!server::wait_unless_stopped(stop.get_token(), 60s));
}
