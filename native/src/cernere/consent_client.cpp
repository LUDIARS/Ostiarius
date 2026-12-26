// Domain: face-verification
#include "cernere/consent_client.hpp"

#include "face/local_store.hpp"
#include "server/message.hpp"

namespace ostiarius::cernere {

namespace {

using lapilli::Json;

portus::FetchRequest json_post(const std::string& token, const Json& body) {
    portus::FetchRequest request;
    request.timeout_ms = server::kScreenTimeoutMs;
    request.method = "POST";
    request.headers = {{"authorization", "Bearer " + token}, {"content-type", "application/json"}};
    request.body = lapilli::json::stringify(body);
    return request;
}

} // namespace

std::optional<ConsentPolicy> ConsentClient::fetch_policy() const {
    try {
        portus::FetchRequest request;
        request.timeout_ms = server::kScreenTimeoutMs;
        const auto response = fetch_(base_url_ + "/api/identity/face-consent/policy", request);
        if (!response.ok()) return std::nullopt;
        const auto body = lapilli::json::try_parse(response.body);
        auto version = server::string_field(body, "version");
        auto text = server::string_field(body, "text");
        if (!version || version->empty() || !text || text->empty()) return std::nullopt;
        return ConsentPolicy{std::move(*version), std::move(*text)};
    } catch (const portus::FetchError&) {
        return std::nullopt;
    }
}

ConsentAnswer ConsentClient::record_consent(const std::string& student_access_token, const std::string& policy_version) const {
    portus::FetchResponse response;
    try {
        response = fetch_(base_url_ + "/api/identity/face-consent",
                          json_post(student_access_token, Json{{"policyVersion", policy_version}, {"facilityId", facility_id_}}));
    } catch (const portus::FetchError&) {
        return {std::nullopt, ConsentFailure::unknown};
    }
    if (response.status == 409) return {std::nullopt, ConsentFailure::policy_outdated};
    if (response.status >= 500) return {std::nullopt, ConsentFailure::unknown};
    if (!response.ok()) return {std::nullopt, ConsentFailure::refused};
    const auto body = lapilli::json::try_parse(response.body);
    const auto consent_id = server::string_field(body, "consentId");
    if (!consent_id) return {std::nullopt, ConsentFailure::unknown};
    return {RecordedConsent{*consent_id, policy_version, face::cernere_time(server::field(body, "at")).value_or(now_())}};
}

bool ConsentClient::revoke_consent(const RevokeConsentInput& input) const {
    try {
        const Json payload{{"userId", input.user_id}, {"facilityId", facility_id_}, {"revokedBy", input.revoked_by}};
        return call_(IdentityCommand::revoke_face_consent, payload, std::chrono::milliseconds(server::kSyncTimeoutMs)).body.has_value();
    } catch (const std::runtime_error&) {
        return false;
    }
}

} // namespace ostiarius::cernere
