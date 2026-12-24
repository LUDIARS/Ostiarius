// Domain: attendance-delivery
#include "routes/automatic_checkin_routes.hpp"

#include <memory>
#include <unordered_map>

namespace ostiarius::routes {

using server::error_response;
using server::Response;

namespace {

constexpr std::size_t kMaxUsedNonces = 10'000;

/** 期限までの間、一度使った nonce を覚える。 */
using UsedNonces = std::unordered_map<std::string, double>;

Response attest(const AutomaticCheckinDeps& deps, UsedNonces& used, const server::Request& request) {
    if (!deps.is_on_venue_lan(request)) return error_response("same_lan_required", 403);
    const auto raw = server::string_field(server::json_body(request), "challenge");
    if (!raw) return error_response("challenge_required", 400);
    const std::int64_t now = deps.now();
    const auto challenge = checkin::verify_facility_challenge(*raw, deps.config.secret, deps.facility_id, deps.lan_id, now);
    if (!challenge) return error_response("invalid_challenge", 401);
    std::erase_if(used, [now](const auto& entry) { return entry.second <= static_cast<double>(now); });
    if (used.contains(challenge->nonce)) return error_response("challenge_replayed", 409);
    if (used.size() >= kMaxUsedNonces) return error_response("busy", 503);
    used.emplace(challenge->nonce, challenge->expires_at);
    attestation::SignableAttestation payload;
    payload.sub = challenge->sub;
    payload.placeId = deps.facility_id;
    payload.lanId = deps.lan_id;
    payload.nonce = challenge->nonce;
    payload.issuedAt = now;
    payload.method = "session";
    payload.assurance = "low";
    payload.purpose = "attendance";
    return server::json_response(lapilli::Json{{"attestation", attestation::sign_attestation(payload, deps.private_key)}});
}

} // namespace

void add_automatic_checkin_routes(server::Router& router, const AutomaticCheckinDeps& deps) {
    router.post("/checkin/automatic", [deps, used = std::make_shared<UsedNonces>()](server::Context& context) {
        return attest(deps, *used, context.request).set("cache-control", "no-store");
    });
}

} // namespace ostiarius::routes
