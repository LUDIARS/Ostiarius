// Domain: onsite-mfa
#include "onsite_mfa/completion.hpp"
#include "contracts/contract_runtime.hpp" /* augur-inject:import:e1fd2c0f */
#include "../contracts/complete_onsite_mfa.hpp" /* augur-inject:contract-predicate:3c0dc50f */

namespace ostiarius::onsite_mfa {

std::optional<View> complete_onsite_mfa(const CompletionDeps& deps, const std::string& session_id, const Identity& identity) { return ::augur::invoke_observed(::augur::ContractSpec{"C-14", "f7ba5b72", "src/onsite_mfa/completion.cpp:6"}, ostiarius::contracts::complete_onsite_mfa_checks, [&]() -> std::optional<View> { /* augur-inject:contract-wrap:f7ba5b72 */
    const auto nonce = deps.sessions.claim(session_id);
    if (!nonce) return std::nullopt;
    attestation::SignableAttestation payload;
    payload.sub = identity.sub;
    payload.placeId = deps.facility_id;
    payload.lanId = deps.lan_id;
    payload.nonce = *nonce;
    payload.issuedAt = deps.sessions.now();
    payload.method = identity.method;
    payload.assurance = identity.assurance;
    payload.purpose = "mfa";
    const auto token = attestation::sign_attestation(payload, deps.private_key);
    cernere::SubmitError error;
    try {
        error = deps.submit(token);
    } catch (const std::exception&) {
        error = "submit_failed";
    }
    deps.sessions.settle(session_id, std::move(error));
    return deps.sessions.view(session_id);
}, deps, session_id, identity); /* augur-inject:contract-end:f7ba5b72 */ }

} // namespace ostiarius::onsite_mfa
