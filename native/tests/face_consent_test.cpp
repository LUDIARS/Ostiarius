// Domain: face-verification
// 顔の同意と失効を Cernere に合わせる所。失効した同意が、有効なまま手元に残らないことを確かめる。
#include <map>
#include <string>
#include <vector>

#include "cernere/consent_client.hpp"
#include "cernere/face_sync.hpp"
#include "face/local_store.hpp"
#include "lapilli/test/check.hpp"
#include "temp_dir.hpp"

namespace {

using lapilli::Json;
namespace cernere = ostiarius::cernere;
namespace face = ostiarius::face;
namespace server = ostiarius::server;
namespace store = ostiarius::store;

constexpr std::int64_t kNow = 1'800'000'000'000;  // 2027-01-15T08:00:00.000Z
constexpr const char* kModel = "insightface/glintr100@1";

/** path (query を除く) ごとの答え。受けた要求は残す。 */
struct FakeCernere {
    struct Received {
        std::string url;
        std::string body;
    };
    std::map<std::string, portus::FetchResponse> replies;
    std::vector<Received> received;

    void reply(const std::string& path, int status, const Json& body) {
        portus::FetchResponse response;
        response.status = status;
        response.body = lapilli::json::stringify(body);
        replies[path] = std::move(response);
    }
    server::Fetch fetch() {
        return [this](const std::string& url, const portus::FetchRequest& request) {
            received.push_back({url, request.body});
            const auto path = url.substr(std::string("http://cernere.test").size());
            const auto found = replies.find(path.substr(0, path.find('?')));
            if (found != replies.end()) return found->second;
            portus::FetchResponse missing;
            missing.status = 404;
            missing.body = "{}";
            return missing;
        };
    }
};

struct Venue {
    ostiarius::test::TempDir dir;
    store::Store db = store::Store::open(dir.path / "ostiarius.db", [] { return kNow; });
    face::LocalFaceKeys keys = face::load_local_face_keys(dir.path, kNow);
    FakeCernere cernere;

    void enroll(const std::string& user_id) {
        std::vector<float> embedding(512, 0.0F);
        embedding[1] = 1.0F;
        face::StoreTemplateInput input;
        input.userId = user_id;
        input.facilityId = "place";
        input.embedding = embedding;
        input.modelId = kModel;
        input.quality = 1;
        input.state = store::FaceTemplateState::active;
        face::store_face_template(db, keys, input);
        store::FaceConsentCopyRecord copy;
        copy.userId = user_id;
        copy.consentId = "copied-before";
        copy.policyVersion = "v1";
        copy.at = kNow - 1000;
        face::store_face_consent_copy(db, copy);
    }
    cernere::FaceSyncResult sync() {
        return cernere::sync_face_data({db, cernere::identity_over_http("http://cernere.test", cernere::static_service_token_provider("token"), cernere.fetch()), "place",
                                        [](const std::string&) {}});
    }
    std::size_t matchable() { return face::build_face_roster(db, keys, kModel, kNow).userIds.size(); }
};

Json consent(const char* id, const Json& at, const Json& revoked_at) {
    return Json{{"userId", "student-1"}, {"consentId", id}, {"policyVersion", id}, {"at", at}, {"revokedAt", revoked_at}};
}

} // namespace

LAPILLI_TEST("a revoked consent is never copied as valid, whatever the form of the time") {
    const std::vector<Json> forms{"2026-12-21T00:00:00.000Z", "2026-12-21T09:00:00+09:00", kNow, "unreadable", "", true, Json::object()};
    for (const auto& revoked_at : forms) {
        Venue venue;
        venue.enroll("student-1");
        LAPILLI_CHECK_EQ(venue.matchable(), std::size_t{1});
        venue.cernere.reply("/api/identity/face-consents", 200,
                            Json{{"consents", Json::array({consent("c1", "2026-12-20T01:02:03.456Z", revoked_at)})}});
        const auto result = venue.sync();
        LAPILLI_CHECK(result.consents.ok);
        LAPILLI_CHECK_EQ(result.consents.applied, std::int64_t{1});
        LAPILLI_CHECK(venue.db.count_face_subject_rows("student-1") == store::FaceSubjectRowCounts{});
        LAPILLI_CHECK_EQ(venue.matchable(), std::size_t{0});
    }
}

LAPILLI_TEST("the newest valid consent is copied even when an older one was replaced") {
    const auto older = consent("older", "2026-01-01T00:00:00.000Z", "2026-06-01T00:00:00.000Z");
    const auto newer = consent("newer", "2026-06-01T00:00:00.000Z", nullptr);
    for (const auto& consents : {Json::array({older, newer}), Json::array({newer, older})}) {
        Venue venue;
        venue.enroll("student-1");
        venue.cernere.reply("/api/identity/face-consents", 200, Json{{"consents", consents}});
        LAPILLI_CHECK_EQ(venue.sync().consents.applied, std::int64_t{2});
        const auto copy = venue.db.get_face_consent_copy("student-1");
        LAPILLI_CHECK(copy.has_value());
        LAPILLI_CHECK_EQ(copy->consent_id, std::string("newer"));
        LAPILLI_CHECK_EQ(copy->at, std::int64_t{1'780'272'000'000});
        LAPILLI_CHECK(!copy->revoked_at);
        LAPILLI_CHECK_EQ(venue.matchable(), std::size_t{1});
    }
}

LAPILLI_TEST("revocations are asked for with an ISO time and delete the registration") {
    Venue venue;
    venue.enroll("student-1");
    venue.cernere.reply("/api/identity/face-revocations", 200,
                        Json{{"revocations", Json::array({Json{{"userId", "student-1"}, {"facilityId", "place"}, {"reason", "withdrawn"},
                                                               {"at", "2027-01-15T07:00:00.000Z"}}})}});
    const auto result = venue.sync();
    LAPILLI_CHECK(result.revocations.ok);
    LAPILLI_CHECK_EQ(result.revocations.applied, std::int64_t{1});
    LAPILLI_CHECK_EQ(venue.matchable(), std::size_t{0});
    LAPILLI_CHECK_EQ(venue.cernere.received.at(0).url,
                     std::string("http://cernere.test/api/identity/face-revocations?facilityId=place&since=2026-12-16T08%3A00%3A00.000Z"));
    venue.sync();
    LAPILLI_CHECK_EQ(venue.cernere.received.at(2).url,
                     std::string("http://cernere.test/api/identity/face-revocations?facilityId=place&since=2027-01-15T07%3A59%3A00.000Z"));
}

LAPILLI_TEST("times from Cernere are read as ISO text or as epoch milliseconds") {
    const auto read = [](const Json& value) { return face::cernere_time(&value); };
    LAPILLI_CHECK(!face::cernere_time(nullptr));
    LAPILLI_CHECK_EQ(read("2027-01-15T08:00:00.000Z").value_or(0), kNow);
    LAPILLI_CHECK_EQ(read(kNow).value_or(0), kNow);
    for (const auto& value : std::vector<Json>{"", "x", "2027-01-15T08:00:00", 1e300, nullptr, true}) LAPILLI_CHECK(!read(value));
}

LAPILLI_TEST("the consent is recorded with the version that was shown") {
    FakeCernere fake;
    const cernere::ConsentClient client("http://cernere.test", cernere::identity_over_http("http://cernere.test", cernere::static_service_token_provider("token"), fake.fetch()), "place", fake.fetch(),
                                        [] { return kNow; });
    LAPILLI_CHECK(!client.fetch_policy());
    fake.reply("/api/identity/face-consent/policy", 200, Json{{"version", "v7"}});
    LAPILLI_CHECK(!client.fetch_policy());
    fake.reply("/api/identity/face-consent/policy", 200, Json{{"version", "v7"}, {"text", "同意文"}});
    const auto policy = client.fetch_policy();
    LAPILLI_CHECK(policy.has_value());
    LAPILLI_CHECK_EQ(policy->version, std::string("v7"));
    LAPILLI_CHECK_EQ(policy->text, std::string("同意文"));

    fake.received.clear();
    fake.reply("/api/identity/face-consent", 201, Json{{"consentId", "c1"}, {"at", "2027-01-15T07:00:00.000Z"}});
    const auto answer = client.record_consent("student-token", policy->version);
    LAPILLI_CHECK(answer.recorded.has_value());
    LAPILLI_CHECK_EQ(answer.recorded->policy_version, std::string("v7"));
    LAPILLI_CHECK_EQ(answer.recorded->at, kNow - 3'600'000);
    LAPILLI_CHECK(lapilli::json::parse(fake.received.at(0).body) == (Json{{"policyVersion", "v7"}, {"facilityId", "place"}}));

    // 版が変わっていたら、ほかの版で記録し直さない。
    for (const int status : {409, 400, 404, 422, 500}) {
        fake.received.clear();
        fake.reply("/api/identity/face-consent", status, Json::object());
        const auto refused = client.record_consent("student-token", "v7");
        LAPILLI_CHECK(!refused.recorded);
        LAPILLI_CHECK_EQ(refused.failure == cernere::ConsentFailure::policy_outdated, status == 409);
        LAPILLI_CHECK_EQ(fake.received.size(), std::size_t{1});
    }
}

LAPILLI_TEST("a revocation sends only what Cernere accepts") {
    FakeCernere fake;
    fake.reply("/api/identity/face-consent/revoke", 200, Json{{"ok", true}});
    const cernere::ConsentClient client("http://cernere.test", cernere::identity_over_http("http://cernere.test", cernere::static_service_token_provider("token"), fake.fetch()), "place", fake.fetch());
    LAPILLI_CHECK(client.revoke_consent({"student-1", "staff-1"}));
    LAPILLI_CHECK(lapilli::json::parse(fake.received.at(0).body) ==
                  (Json{{"userId", "student-1"}, {"facilityId", "place"}, {"revokedBy", "staff-1"}}));
}
