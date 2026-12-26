// Domain: native-runtime
// 外のサービスを待つ上限。遅い相手が、画面・死活の口・裏の同期を長く止めないことを確かめる。
#include <map>
#include <string>

#include "cernere/consent_client.hpp"
#include "cernere/student_auth.hpp"
#include "face/sidecar_client.hpp"
#include "lapilli/test/check.hpp"

namespace {

namespace cernere = ostiarius::cernere;
namespace server = ostiarius::server;

/** どの口を何ミリ秒まで待つ約束で呼んだか。答えはいつも 503。 */
struct Waits {
    std::map<std::string, int> by_path;

    server::Fetch fetch() {
        return [this](const std::string& url, const portus::FetchRequest& request) {
            by_path[url.substr(std::string("http://outside.test").size())] = request.timeout_ms;
            portus::FetchResponse response;
            response.status = 503;
            return response;
        };
    }
};

constexpr const char* kOutside = "http://outside.test";

} // namespace

LAPILLI_TEST("the health check gives up on the face process after a second") {
    Waits waits;
    const ostiarius::face::SidecarClient sidecar(kOutside, waits.fetch());
    LAPILLI_CHECK(!sidecar.health().ok);
    LAPILLI_CHECK_THROWS_AS(sidecar.analyze("frame", "quality"), ostiarius::face::SidecarError);
    LAPILLI_CHECK_THROWS_AS(sidecar.embed("photo"), ostiarius::face::SidecarError);
    LAPILLI_CHECK_EQ(waits.by_path.at("/v1/health"), 1'000);
    LAPILLI_CHECK_EQ(waits.by_path.at("/v1/analyze"), 8'000);
    LAPILLI_CHECK_EQ(waits.by_path.at("/v1/embed-batch"), 8'000);
}

LAPILLI_TEST("screens wait eight seconds for Cernere, and retries fifteen") {
    Waits waits;
    const auto token = [] { return std::string("service"); };
    const cernere::ConsentClient consent(kOutside, cernere::identity_over_http(kOutside, token, waits.fetch()), "place", waits.fetch(), [] { return std::int64_t{0}; });
    LAPILLI_CHECK(!consent.fetch_policy());
    LAPILLI_CHECK(!consent.record_consent("student", "v1").recorded);
    LAPILLI_CHECK(!consent.revoke_consent({"student-1", "staff-1"}));
    const cernere::StudentAuth students(kOutside, token, true, waits.fetch());
    LAPILLI_CHECK(!students.resolve("code"));
    LAPILLI_CHECK_EQ(waits.by_path.at("/api/identity/face-consent/policy"), 8'000);
    LAPILLI_CHECK_EQ(waits.by_path.at("/api/identity/face-consent"), 8'000);
    LAPILLI_CHECK_EQ(waits.by_path.at("/api/auth/code/exchange"), 8'000);
    LAPILLI_CHECK_EQ(waits.by_path.at("/api/identity/face-consent/revoke"), 15'000);
}
