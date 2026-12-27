// Domain: venue-registration
#pragma once
// C-25 submit_venue_registration_attestation(options, attestation): 送るのは purpose:"registration" の attestation だけ、結果は固定語彙。
#include "contracts/submitted_attestation.hpp"

namespace ostiarius::contracts {
inline const auto submit_venue_registration_attestation_checks = augur::predicates(
    [](const auto&, const std::string& attestation) -> augur::Verdict { return support::submittable(attestation, "registration"); },
    [](const auto& error, const auto&, const std::string&) -> augur::Verdict {
        return support::fixed_vocabulary(error, cernere::venue_registration_error_codes());
    });
}
