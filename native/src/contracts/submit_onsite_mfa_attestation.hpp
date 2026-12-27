// Domain: onsite-mfa
#pragma once
// C-13 submit_onsite_mfa_attestation(options, attestation): 送るのは purpose:"mfa" の attestation だけ、結果は固定語彙。
#include "contracts/submitted_attestation.hpp"

namespace ostiarius::contracts {
inline const auto submit_onsite_mfa_attestation_checks = augur::predicates(
    [](const auto&, const std::string& attestation) -> augur::Verdict { return support::submittable(attestation, "mfa"); },
    [](const auto& error, const auto&, const std::string&) -> augur::Verdict {
        return support::fixed_vocabulary(error, cernere::onsite_mfa_error_codes());
    });
}
