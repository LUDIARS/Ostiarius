// Domain: venue-registration
#pragma once
// C-26 issue_venue_registration(deps, nonce): 同じ nonce は 1 回だけ署名して送る。結果は固定語彙。
#include "contracts/submitted_attestation.hpp"

namespace ostiarius::contracts {
inline const auto issue_venue_registration_checks = augur::post_only([](const auto& error, const auto&, const auto&) -> augur::Verdict {
    if (error && *error == "nonce_reused") return augur::pass();
    return support::fixed_vocabulary(error, cernere::venue_registration_error_codes());
});
}
