// Domain: process-chain
// 顔の登録の始めと同意を、画面からのチェーンで受ける所。遅い Cernere でも画面を待たせず、二度動かさず、途中で落ちたことが分かることを確かめる。
#include <condition_variable>
#include <deque>
#include <fstream>
#include <iterator>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "chain/chain_records.hpp"
#include "lapilli/test/check.hpp"
#include "routes/chain_routes.hpp"
#include "routes/enroll_chains.hpp"
#include "routes/review_routes.hpp"
#include "server/app.hpp"
#include "temp_dir.hpp"

namespace {

using namespace std::chrono_literals;
using lapilli::Json;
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

/** 本物の fetch と同じく、待つ間は実行権を手放す。止めた path は、放すまで答えない。 */
class FakeCernere {
public:
    explicit FakeCernere(server::Turn& turn) : turn_(turn) {
        reply(kPolicy, 200, Json{{"version", "v7"}, {"text", "同意の文面"}});
        reply(kExchange, 200, Json{{"userId", "student-1"}, {"accessToken", kStudentToken}, {"expiresIn", 900}});
        reply(kConsent, 201, Json{{"consentId", "c1"}, {"at", "2027-01-15T07:00:00.000Z"}});
    }
    void reply(const std::string& path, int status, const Json& body) {
        const std::lock_guard lock(mutex_);
        replies_[path].status = status;
        replies_[path].body = lapilli::json::stringify(body);
    }
    void hold(const std::string& path) {
        const std::lock_guard lock(mutex_);
        held_ = path;
    }
    void release() {
        const std::lock_guard lock(mutex_);
        held_.clear();
        changed_.notify_all();
    }
    void wait_for(const std::string& path) {
        std::unique_lock lock(mutex_);
        changed_.wait_for(lock, 10s, [&] { return calls_[path] > 0; });
    }
    int calls(const std::string& path) {
        const std::lock_guard lock(mutex_);
        return calls_[path];
    }
    server::Fetch fetch() {
        return [this](const std::string& url, const portus::FetchRequest&) {
            const server::Turn::Release release(turn_);
            const auto path = url.substr(std::string(kBase).size());
            std::unique_lock lock(mutex_);
            ++calls_[path];
            changed_.notify_all();
            changed_.wait(lock, [&] { return held_ != path; });
            return replies_.at(path);
        };
    }

private:
    server::Turn& turn_;
    std::mutex mutex_;
    std::condition_variable changed_;
    std::map<std::string, portus::FetchResponse> replies_;
    std::map<std::string, int> calls_;
    std::string held_;
};

struct Answer {
    int status = 0;
    Json body;
    [[nodiscard]] std::string state() const { return body.value("chainState", std::string()); }
    [[nodiscard]] std::string refused() const { return body.contains("error") ? body.at("error").value("code", std::string()) : std::string(); }
};

struct Venue {
    ostiarius::test::TempDir dir;
    server::Turn turn;
    FakeCernere cernere{turn};
    store::Store db = store::Store::open(dir.path / "ostiarius.db");
    face::LocalFaceKeys keys = face::load_local_face_keys(dir.path);
    face::StaffSessionStore staff;
    face::EnrollmentSessionStore enrollment;
    std::unique_ptr<chain::ScreenChains> chains;
    std::unique_ptr<server::App> app;
    std::string teacher = staff.create("teacher-1");
    std::string other = staff.create("teacher-2");

    Venue() { boot(); }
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
        server::AppOptions options;
        options.allowed_hosts = [] { return ostiarius::http_security::AllowedHosts{{"localhost"}, 17590, {}}; };
        app = std::make_unique<server::App>(turn, std::move(options));
        routes::add_enroll_routes(app->router(), enroll);
        routes::add_chain_routes(app->router(), {*chains, staff});
        routes::add_review_routes(app->router(),
                                  {staff, {db, keys, enrollment, "model", "place"}, {call, "place", {"teacher"}}, student_auth, consent, true, chains.get()});
    }
    Answer ask(const std::string& method, const std::string& target, const Json& body, const std::string& token) {
        server::Request request;
        request.method = method;
        request.target = target;
        request.headers.add("host", "localhost:17590");
        if (!token.empty()) request.headers.add("x-ostiarius-staff", token);
        request.remote_address = "127.0.0.1";
        if (method == "POST") request.body = lapilli::json::stringify(body);
        auto admitted = app->admit(request);
        const auto response = std::holds_alternative<server::Response>(admitted) ? std::get<server::Response>(admitted)
                                                                                : app->handle(request, std::get<server::App::Admitted>(admitted));
        return {response.status, lapilli::json::try_parse(response.body).value_or(Json())};
    }
    Answer post(const std::string& path, const Json& body) { return ask("POST", path, body, teacher); }
    Answer read(const std::string& id, const std::string& token) { return ask("GET", "/api/chains/" + id + "/1?afterSeq=0", {}, token); }
    /** 終わるまで読む。 */
    Answer finish(const std::string& id) {
        Answer out;
        for (int i = 0; i < 100; ++i) {
            out = read(id, teacher);
            if (out.status != 200 || out.state() != "pending") break;
            std::this_thread::sleep_for(20ms);
        }
        return out;
    }
    std::string enrolled() {
        const auto started = post("/identity/enroll/start", Json{{"studentAuthCode", kCode}});
        return started.body.at("enrollId").get<std::string>();
    }
};

std::string chain_id(int number) {
    return "0f8fad5b-d9cb-469f-a165-7086772895" + std::to_string(10 + number);
}

Json ctx(const std::string& id) { return Json{{"chain", id}, {"call", "1"}, {"unitLimit", 256}}; }

Json start_body(const std::string& id) { return Json{{"studentAuthCode", kCode}, {"ctx", ctx(id)}}; }

Json consent_body(const std::string& id, const std::string& enroll_id) { return Json{{"enrollId", enroll_id}, {"accepted", true}, {"ctx", ctx(id)}}; }

/** 段の状態と、失敗の理由・残った副作用 ("failed:policy-changed:none")。 */
std::string step(const Answer& answer, const std::string& name) {
    for (const auto& row : answer.body.at("trace")) {
        if (row.at("name") != Json(name)) continue;
        auto out = row.at("status").get<std::string>();
        if (row.contains("error")) out += ":" + row.at("error").at("kind").get<std::string>() + ":" + row.value("effect", std::string("-"));
        return out;
    }
    return "none";
}

std::string read_file(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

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
    const auto answer = venue.read(cut, venue.teacher);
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
