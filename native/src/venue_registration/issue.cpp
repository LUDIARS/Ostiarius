// Domain: venue-registration
#include "venue_registration/issue.hpp"

#include "attestation/venue_registration.hpp"
#include "contracts/contract_runtime.hpp" /* augur-inject:import:e4e14c47 */
#include "../contracts/issue_venue_registration.hpp" /* augur-inject:contract-predicate:b1075330 */

namespace ostiarius::venue_registration {

namespace {
constexpr std::int64_t kRetentionMs = 10 * 60'000;
}

bool NonceLedger::claim(const std::string& nonce) {
    const std::int64_t now = now_();
    std::erase_if(seen_at_, [now](const auto& entry) { return entry.second + kRetentionMs <= now; });
    return seen_at_.emplace(nonce, now).second;
}

cernere::SubmitError issue_venue_registration(const IssueDeps& deps, const std::string& nonce) { return ::augur::invoke_observed(::augur::ContractSpec{"C-26", "b5b81028", "src/venue_registration/issue.cpp:18"}, ostiarius::contracts::issue_venue_registration_checks, [&]() -> cernere::SubmitError { /* augur-inject:contract-wrap:b5b81028 */
    if (!deps.nonces.claim(nonce)) return std::string(kNonceReused);
    const auto token =
        attestation::sign_venue_registration_attestation({deps.facility_id, deps.lan_id, nonce, deps.nonces.now()}, deps.private_key);
    try {
        return deps.submit(token);
    } catch (const std::exception&) {
        return "submit_failed";
    }
}, deps, nonce); /* augur-inject:contract-end:b5b81028 */ }

} // namespace ostiarius::venue_registration
