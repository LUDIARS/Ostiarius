// Domain: face-verification
#include "cernere/consent_outbox.hpp"

#include "server/message.hpp"

namespace ostiarius::cernere {

namespace {

using lapilli::Json;

std::optional<RevokeConsentInput> parse_revocation(const std::string& payload) {
    const auto parsed = lapilli::json::try_parse(payload);
    const auto user_id = server::string_field(parsed, "userId");
    if (!user_id || user_id->empty()) return std::nullopt;
    return RevokeConsentInput{*user_id, server::string_field(parsed, "consentId"), server::string_field(parsed, "revokedBy").value_or("")};
}

} // namespace

void enqueue_consent_revocation(store::Store& db, const RevokeConsentInput& input) {
    db.enqueue_outbox(std::string(kConsentRevokeTarget),
                      lapilli::json::stringify(Json{{"userId", input.user_id},
                                                    {"consentId", input.consent_id ? Json(*input.consent_id) : Json(nullptr)},
                                                    {"revokedBy", input.revoked_by}}));
}

void retry_consent_revocations(store::Store& db, const ConsentClient& client) {
    for (const auto& row : db.list_due_outbox()) {
        if (row.target != kConsentRevokeTarget) continue;
        const auto input = parse_revocation(row.payload);
        if (!input || client.revoke_consent(*input)) db.acknowledge_outbox(row.id);
        else db.defer_outbox(row);
    }
}

} // namespace ostiarius::cernere
