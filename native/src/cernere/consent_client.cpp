// Domain: face-verification
#include "cernere/consent_client.hpp"

#include "server/message.hpp"

namespace ostiarius::cernere {

namespace {

using lapilli::Json;

portus::FetchRequest json_post(const std::string& token, const Json& body) {
    portus::FetchRequest request;
    request.method = "POST";
    request.headers = {{"authorization", "Bearer " + token}, {"content-type", "application/json"}};
    request.body = lapilli::json::stringify(body);
    return request;
}

} // namespace

std::optional<RecordedConsent> ConsentClient::record_consent(const std::string& student_access_token,
                                                             const std::vector<std::string_view>& policy_versions) const {
    for (const auto version : policy_versions) {
        portus::FetchResponse response;
        try {
            response = fetch_(base_url_ + "/api/identity/face-consent",
                              json_post(student_access_token, Json{{"policyVersion", version}, {"facilityId", facility_id_}}));
        } catch (const portus::FetchError&) {
            return std::nullopt;
        }
        if (!response.ok()) {
            if (response.status == 400 || response.status == 404 || response.status == 422) continue;
            return std::nullopt;
        }
        const auto body = lapilli::json::try_parse(response.body);
        const auto consent_id = server::string_field(body, "consentId");
        if (!consent_id) return std::nullopt;
        const auto* at = server::field(body, "at");
        return RecordedConsent{*consent_id, std::string(version),
                               at && at->is_number() ? static_cast<std::int64_t>(lapilli::json::js_number_value(*at)) : now_()};
    }
    return std::nullopt;
}

bool ConsentClient::revoke_consent(const RevokeConsentInput& input) const {
    try {
        const Json body{{"userId", input.user_id},
                        {"consentId", input.consent_id ? Json(*input.consent_id) : Json(nullptr)},
                        {"facilityId", facility_id_},
                        {"revokedBy", input.revoked_by}};
        return fetch_(base_url_ + "/api/identity/face-consent/revoke", json_post(service_token_(), body)).ok();
    } catch (const std::runtime_error&) {
        return false;
    }
}

} // namespace ostiarius::cernere
