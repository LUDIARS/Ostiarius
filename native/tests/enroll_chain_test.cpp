// Domain: process-chain
// 顔の登録の始めと同意を、画面からのチェーンで受ける所。遅い Cernere でも画面を待たせず、二度動かさず、途中で落ちたことが分かることを確かめる。
#include <string>
#include <vector>

#include "chain/chain_records.hpp"
#include "chain_world.hpp"
#include "lapilli/test/check.hpp"
#include "routes/chain_routes.hpp"
#include "routes/enroll_chains.hpp"
#include "routes/review_routes.hpp"
#include "temp_dir.hpp"

namespace {

using namespace std::chrono_literals;
using namespace ostiarius::test;
namespace cernere = ostiarius::cernere;
namespace chain = ostiarius::chain;
namespace face = ostiarius::face;
namespace routes = ostiarius::routes;
namespace server = ostiarius::server;
namespace store = ostiarius::store;

constexpr const char* kBase = "http://cernere.test";
constexpr const char* kPolicy = "/api/identity/face-consent/policy";
constexpr const char* kExchange = "/api/auth/code/exchange";
constexpr const char* kConsent = "/api/identity/face-consent";
constexpr const char* kCode = "one-time-code-0123456789";
constexpr const char* kStudentToken = "student-access-token-0123456789";

struct Venue {
    ostiarius::test::TempDir dir;
    server::Turn turn;
    FakeOutside cernere{turn};
    store::Store db = store::Store::open(dir.path / "ostiarius.db");
    face::LocalFaceKeys keys = face::load_local_face_keys(dir.path);
    face::StaffSessionStore staff;
    face::EnrollmentSessionStore enrollment;
    std::unique_ptr<chain::ScreenChains> chains;
    std::unique_ptr<server::App> app;
    std::string teacher = staff.create("teacher-1");
    std::string other = staff.create("teacher-2");

    Venue() {
        cernere.reply(kPolicy, 200, Json{{"version", "v7"}, {"text", "同意の文面"}});
        cernere.reply(kExchange, 200, Json{{"userId", "student-1"}, {"accessToken", kStudentToken}, {"expiresIn", 900}});
        cernere.reply(kConsent, 201, Json{{"consentId", "c1"}, {"at", "2027-01-15T07:00:00.000Z"}});
        boot();
    }
    ~Venue() { cernere.release(); }

    std::filesystem::path records() const { return dir.path / "chain-records.db"; }

    /** 起動し直すときも呼ぶ。登録のセッションは、本物と同じく残らない。 */
    void boot() {
        app.reset();
        chains = std::make_unique<chain::ScreenChains>(chain::ScreenChainsOptions{.records = records(), .log = [](const std::string&) {}, .max_active = 2}, turn);
        const auto call = cernere::identity_over_http(kBase, cernere::static_service_token_provider("token"), cernere.fetch());
        const cernere::StudentAuth student_auth(kBase, cernere::static_service_token_provider("token"), true, cernere.fetch());
        const cernere::ConsentClient consent(kBase, call, "place", cernere.fetch());
        const routes::EnrollRouteDeps enroll{db, staff, enrollment, keys, face::SidecarClient("http://sidecar.test", cernere.fetch()), student_auth, consent,
                                             true, "model", "place", chains.get()};
        routes::add_enroll_chains(*chains, enroll);
        chains->open();
        app = make_app(turn);
        routes::add_enroll_routes(app->router(), enroll);
        routes::add_chain_routes(app->router(), {*chains, *chains, staff});
        routes::add_review_routes(app->router(),
                                  {staff, {db, keys, enrollment, "model", "place"}, {call, "place", {"teacher"}}, student_auth, consent, true, chains.get()});
    }
    Answer ask(const std::string& method, const std::string& target, const Json& body, const std::string& token) {
        std::vector<std::pair<std::string, std::string>> headers;
        if (!token.empty()) headers.emplace_back("x-ostiarius-staff", token);
        return ostiarius::test::ask(*app, method, target, body, headers);
    }
    Answer post(const std::string& path, const Json& body) { return ask("POST", path, body, teacher); }
    Answer read(const std::string& id, const std::string& token) { return ask("GET", "/api/chains/" + id + "/1?afterSeq=0", {}, token); }
    Answer finish(const std::string& id) {
        return read_to_end([&] { return read(id, teacher); });
    }
    std::string enrolled() {
        const auto started = post("/identity/enroll/start", Json{{"studentAuthCode", kCode}});
        return started.body.at("enrollId").get<std::string>();
    }
};

Json start_body(const std::string& id) { return Json{{"studentAuthCode", kCode}, {"ctx", ctx(id)}}; }

Json consent_body(const std::string& id, const std::string& enroll_id) { return Json{{"enrollId", enroll_id}, {"accepted", true}, {"ctx", ctx(id)}}; }

} // namespace

LAPILLI_TEST("a quick start answers at once with the same data as the one-shot endpoint") {
    Venue venue;
    const auto id = chain_id(1);
    const auto answer = venue.post("/identity/enroll/start", start_body(id));
    LAPILLI_CHECK_EQ(answer.status, 200);
    LAPILLI_CHECK_EQ(answer.state(), std::string("succeeded"));
    const auto& data = answer.body.at("data");
    LAPILLI_CHECK(data.at("student").at("userId") == Json("student-1"));
    LAPILLI_CHECK(data.at("consent").at("policyVersion") == Json("v7"));
    LAPILLI_CHECK(data.at("shots").at("required") == Json(6));
    LAPILLI_CHECK_EQ(step(answer, "open"), std::string("succeeded"));

    const auto once = venue.post("/identity/enroll/start", Json{{"studentAuthCode", kCode}});
    LAPILLI_CHECK_EQ(once.status, 200);
    LAPILLI_CHECK(!once.body.contains("chainState"));
    LAPILLI_CHECK(once.body.at("student") == data.at("student"));

    // 続けて同意を記録すると、写しが残る。
    const auto agreed = venue.post("/identity/enroll/consent", consent_body(chain_id(2), data.at("enrollId").get<std::string>()));
    LAPILLI_CHECK_EQ(agreed.state(), std::string("succeeded"));
    LAPILLI_CHECK(agreed.body.at("data") == (Json{{"ok", true}, {"policyVersion", "v7"}}));
    const auto copy = venue.db.get_face_consent_copy("student-1");
    LAPILLI_CHECK(copy.has_value());
    LAPILLI_CHECK_EQ(copy->consent_id, std::string("c1"));
}

LAPILLI_TEST("a slow Cernere is answered with pending and the rest is read later, without running twice") {
    Venue venue;
    venue.cernere.hold(kExchange);
    const auto id = chain_id(1);
    const auto begun = std::chrono::steady_clock::now();
    const auto first = venue.post("/identity/enroll/start", start_body(id));
    LAPILLI_CHECK(std::chrono::steady_clock::now() - begun < 5s);
    LAPILLI_CHECK_EQ(first.status, 200);
    LAPILLI_CHECK_EQ(first.state(), std::string("pending"));
    LAPILLI_CHECK_EQ(step(first, "fetch-policy"), std::string("succeeded"));
    LAPILLI_CHECK_EQ(step(first, "resolve-student"), std::string("running"));

    // 同じ要求の出し直しは、今の様子を返すだけ。中身を変えたら断る。
    LAPILLI_CHECK_EQ(venue.post("/identity/enroll/start", start_body(id)).state(), std::string("pending"));
    auto changed = start_body(id);
    changed["studentAuthCode"] = "another";
    LAPILLI_CHECK_EQ(venue.post("/identity/enroll/start", changed).refused(), std::string("CHAIN_CONFLICT"));
    // ほかの職員には、無いものと同じ。取り消しは受けない。
    LAPILLI_CHECK_EQ(venue.read(id, venue.other).refused(), std::string("CHAIN_NOT_FOUND"));
    LAPILLI_CHECK_EQ(venue.read(id, "").refused(), std::string("CHAIN_UNAUTHENTICATED"));
    const auto cancelled = venue.post("/api/chains/" + id + "/1/cancel", Json{{"cancelId", chain_id(9)}, {"reason", "stop"}});
    LAPILLI_CHECK_EQ(cancelled.refused(), std::string("CHAIN_CANCEL_UNSUPPORTED"));

    venue.cernere.release();
    const auto last = venue.finish(id);
    LAPILLI_CHECK_EQ(last.state(), std::string("succeeded"));
    LAPILLI_CHECK(last.body.at("data").contains("enrollId"));
    LAPILLI_CHECK_EQ(venue.cernere.calls(kExchange), 1);
}

LAPILLI_TEST("requests that cannot start are refused before anything runs") {
    Venue venue;
    LAPILLI_CHECK_EQ(venue.ask("POST", "/identity/enroll/start", start_body(chain_id(1)), "").refused(), std::string("CHAIN_UNAUTHENTICATED"));
    LAPILLI_CHECK_EQ(venue.post("/identity/enroll/start", Json{{"ctx", ctx(chain_id(1))}}).refused(), std::string("CHAIN_INVALID_ARGUMENT"));
    LAPILLI_CHECK_EQ(venue.post("/identity/enroll/start", Json{{"studentAuthCode", kCode}, {"ctx", Json{{"chain", "x"}}}}).refused(), std::string("CHAIN_INVALID_ARGUMENT"));
    LAPILLI_CHECK_EQ(venue.post("/identity/review/reenroll/start", start_body(chain_id(1))).refused(), std::string("CHAIN_INVALID_ARGUMENT"));
    LAPILLI_CHECK_EQ(venue.cernere.calls(kPolicy), 0);
    const auto enroll_id = venue.enrolled();
    auto refused = consent_body(chain_id(2), enroll_id);
    refused["accepted"] = false;
    LAPILLI_CHECK_EQ(venue.post("/identity/enroll/consent", refused).refused(), std::string("CHAIN_INVALID_ARGUMENT"));
    LAPILLI_CHECK_EQ(venue.ask("POST", "/identity/enroll/consent", consent_body(chain_id(2), enroll_id), venue.other).refused(), std::string("CHAIN_FORBIDDEN"));
    LAPILLI_CHECK_EQ(venue.cernere.calls(kConsent), 0);
}

LAPILLI_TEST("a failed step says why, and what may be left behind") {
    Venue venue;
    venue.cernere.reply(kPolicy, 503, Json::object());
    const auto no_policy = venue.post("/identity/enroll/start", start_body(chain_id(1)));
    LAPILLI_CHECK_EQ(no_policy.status, 200);
    LAPILLI_CHECK_EQ(no_policy.state(), std::string("failed"));
    LAPILLI_CHECK_EQ(step(no_policy, "fetch-policy"), std::string("failed:policy-unavailable:none"));
    LAPILLI_CHECK_EQ(step(no_policy, "resolve-student").substr(0, 7), std::string("skipped"));
    LAPILLI_CHECK_EQ(venue.cernere.calls(kExchange), 0);

    venue.cernere.reply(kPolicy, 200, Json{{"version", "v7"}, {"text", "同意の文面"}});
    auto stranger = start_body(chain_id(2));
    stranger["userId"] = "student-2";
    LAPILLI_CHECK_EQ(step(venue.post("/identity/review/reenroll/start", stranger), "resolve-student"), std::string("failed:student-mismatch:committed"));
    auto same = start_body(chain_id(3));
    same["userId"] = "student-1";
    const auto again = venue.post("/identity/review/reenroll/start", same);
    LAPILLI_CHECK_EQ(again.state(), std::string("succeeded"));
    LAPILLI_CHECK(!again.body.at("data").contains("student"));

    venue.cernere.reply(kExchange, 401, Json::object());
    LAPILLI_CHECK_EQ(step(venue.post("/identity/enroll/start", start_body(chain_id(4))), "resolve-student"), std::string("failed:student-auth-failed:unknown"));
}

LAPILLI_TEST("consent failures keep the copy and the record of Cernere in step") {
    const std::vector<std::pair<int, std::string>> cases{
        {409, "failed:policy-changed:none"}, {422, "failed:consent-refused:none"}, {500, "failed:cernere-unavailable:unknown"}};
    for (const auto& [status, expected] : cases) {
        Venue venue;
        const auto enroll_id = venue.enrolled();
        venue.cernere.reply(kConsent, status, Json::object());
        const auto answer = venue.post("/identity/enroll/consent", consent_body(chain_id(1), enroll_id));
        LAPILLI_CHECK_EQ(answer.state(), std::string("failed"));
        LAPILLI_CHECK_EQ(step(answer, "record"), expected);
        LAPILLI_CHECK(!venue.db.get_face_consent_copy("student-1"));
        // 版が変わった登録だけは、取りやめになる。
        const auto next = venue.post("/identity/enroll/consent", consent_body(chain_id(2), enroll_id));
        LAPILLI_CHECK_EQ(step(next, "record"), status == 409 ? std::string("failed:enrollment-expired:none") : expected);
    }
    Venue venue;
    const auto enroll_id = venue.enrolled();
    venue.cernere.hold(kConsent);
    LAPILLI_CHECK_EQ(venue.post("/identity/enroll/consent", consent_body(chain_id(1), enroll_id)).state(), std::string("pending"));
    LAPILLI_CHECK_EQ(venue.ask("DELETE", "/identity/enroll/" + enroll_id, {}, venue.teacher).status, 200);
    venue.cernere.release();
    const auto lost = venue.finish(chain_id(1));
    LAPILLI_CHECK_EQ(step(lost, "record"), std::string("succeeded"));
    LAPILLI_CHECK_EQ(step(lost, "copy"), std::string("failed:enrollment-expired:none"));
    LAPILLI_CHECK(!venue.db.get_face_consent_copy("student-1"));
}

LAPILLI_TEST("a chain cut off by a restart ends as interrupted, and finished ones are still readable") {
    Venue venue;
    const auto done = chain_id(1);
    const auto cut = chain_id(2);
    LAPILLI_CHECK_EQ(venue.post("/identity/enroll/start", start_body(done)).state(), std::string("succeeded"));
    const auto enroll_id = venue.enrolled();
    venue.cernere.hold(kConsent);
    LAPILLI_CHECK_EQ(venue.post("/identity/enroll/consent", consent_body(cut, enroll_id)).state(), std::string("pending"));

    // 記録の置き場は、動いている間、ほかから開けない。
    bool is_refused = false;
    try {
        chain::ChainRecords second(venue.records());
    } catch (const lapilli::sqlite::Error&) {
        is_refused = true;
    }
    LAPILLI_CHECK(is_refused);

    venue.chains->stop();
    LAPILLI_CHECK_EQ(venue.post("/identity/enroll/start", start_body(chain_id(3))).refused(), std::string("CHAIN_UNAVAILABLE"));
    venue.cernere.release();
    venue.app.reset();
    venue.chains.reset();
    const auto file = read_file(venue.records());
    LAPILLI_CHECK(file.find("student-1") != std::string::npos);
    LAPILLI_CHECK_EQ(file.find(kCode), std::string::npos);
    LAPILLI_CHECK_EQ(file.find(kStudentToken), std::string::npos);

    const auto calls = venue.cernere.calls(kConsent);
    venue.boot();
    LAPILLI_CHECK_EQ(venue.read(done, venue.teacher).state(), std::string("succeeded"));
    // 打ち切った結果は、保存し終えるまで見せない。それまでは、前に保存した pending が返る。
    const auto answer = venue.finish(cut);
    LAPILLI_CHECK_EQ(answer.state(), std::string("failed"));
    LAPILLI_CHECK_EQ(step(answer, "record"), std::string("failed:interrupted:unknown"));
    // 出し直しても、もう一度は頼まない。
    LAPILLI_CHECK_EQ(venue.post("/identity/enroll/consent", consent_body(cut, enroll_id)).state(), std::string("failed"));
    LAPILLI_CHECK_EQ(venue.cernere.calls(kConsent), calls);
}

LAPILLI_TEST("too many chains at once are refused, and the one-shot endpoint still answers") {
    Venue venue;
    venue.cernere.hold(kPolicy);
    for (int i = 1; i <= 2; ++i) LAPILLI_CHECK_EQ(venue.post("/identity/enroll/start", start_body(chain_id(i))).state(), std::string("pending"));
    LAPILLI_CHECK_EQ(venue.post("/identity/enroll/start", start_body(chain_id(3))).refused(), std::string("CHAIN_BUSY"));
    venue.cernere.release();
    LAPILLI_CHECK_EQ(venue.finish(chain_id(1)).state(), std::string("succeeded"));
    LAPILLI_CHECK_EQ(venue.finish(chain_id(2)).state(), std::string("succeeded"));
    LAPILLI_CHECK_EQ(venue.post("/identity/enroll/start", start_body(chain_id(3))).state(), std::string("succeeded"));
}
