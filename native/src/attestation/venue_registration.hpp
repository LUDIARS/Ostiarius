// Domain: venue-registration
#pragma once
// server/venue-registration/attestation.ts の移植。会場ネットワーク限定の新規登録の attestation
// (spec/feature/venue-registration.md §3)。本人確認をしないので sub は null、method / assurance は固定。

#include <cstdint>
#include <string>

#include "attestation/attestation.hpp"

namespace ostiarius::attestation {

struct VenueRegistrationAttestationInput {
    std::string placeId;
    std::string lanId;
    std::string nonce;
    std::int64_t issuedAt = 0;
};

std::string sign_venue_registration_attestation(const VenueRegistrationAttestationInput& input, const GatewayKey& key);

} // namespace ostiarius::attestation
