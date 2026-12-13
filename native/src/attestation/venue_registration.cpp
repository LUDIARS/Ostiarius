#include "attestation/venue_registration.hpp"

namespace ostiarius::attestation {

std::string sign_venue_registration_attestation(const VenueRegistrationAttestationInput& input, const GatewayKey& key) {
    return sign_attestation({std::nullopt, input.placeId, input.lanId, input.nonce, input.issuedAt, "lan", "network",
                             "registration"},
                            key);
}

} // namespace ostiarius::attestation
