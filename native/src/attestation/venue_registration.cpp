// Domain: venue-registration
#include "attestation/venue_registration.hpp"
#include "contracts/contract_runtime.hpp" /* augur-inject:import:0687b2da */
#include "../contracts/sign_venue_registration_attestation.hpp" /* augur-inject:contract-predicate:2d9cadfc */

namespace ostiarius::attestation {

std::string sign_venue_registration_attestation(const VenueRegistrationAttestationInput& input, const GatewayKey& key) { return ::augur::invoke_observed(::augur::ContractSpec{"C-24", "c67b33f9", "src/attestation/venue_registration.cpp:6"}, ostiarius::contracts::sign_venue_registration_attestation_checks, [&]() -> std::string { /* augur-inject:contract-wrap:c67b33f9 */
    return sign_attestation({std::nullopt, input.placeId, input.lanId, input.nonce, input.issuedAt, "lan", "network",
                             "registration"},
                            key);
}, input, key); /* augur-inject:contract-end:c67b33f9 */ }

} // namespace ostiarius::attestation
