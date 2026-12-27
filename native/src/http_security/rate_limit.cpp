// Domain: lan-http-security
#include "http_security/rate_limit.hpp"

#include <algorithm>
#include "contracts/contract_runtime.hpp" /* augur-inject:import:44ffecc7 */
#include "../contracts/hit_rate_limit.hpp" /* augur-inject:contract-predicate:069e99d8 */

namespace ostiarius::http_security {

RateLimitResult hit_rate_limit(RateLimitBuckets& buckets, const std::string& key, std::int64_t now,
                               const RateLimitPolicy& policy) { return ::augur::invoke_observed(::augur::ContractSpec{"C-18", "655678f6", "src/http_security/rate_limit.cpp:9"}, ostiarius::contracts::hit_rate_limit_checks, [&]() -> RateLimitResult { /* augur-inject:contract-wrap:655678f6 */
    auto it = buckets.find(key);
    if (it == buckets.end() || now < it->second.window_started_at || now - it->second.window_started_at >= policy.window_ms) {
        it = buckets.insert_or_assign(key, RateLimitBucket{now, 0}).first;
    }
    auto& bucket = it->second;
    bucket.count += 1;
    if (bucket.count <= policy.limit) return {true, 0};
    // Math.max(1, Math.ceil((start + window - now) / 1000))。ここでは start + window - now > 0。
    const std::int64_t remaining = bucket.window_started_at + policy.window_ms - now;
    const std::int64_t seconds = remaining > 0 ? (remaining + 999) / 1000 : -((-remaining) / 1000);
    return {false, std::max<std::int64_t>(1, seconds)};
}, buckets, key, now, policy); /* augur-inject:contract-end:655678f6 */ }

void sweep_rate_limit(RateLimitBuckets& buckets, std::int64_t now, std::int64_t window_ms) {
    for (auto it = buckets.begin(); it != buckets.end();) {
        if (now - it->second.window_started_at >= window_ms) {
            it = buckets.erase(it);
        } else {
            ++it;
        }
    }
}

RateLimitResult RateLimiter::hit(std::string_view remote_address_or_unknown, std::int64_t now) {
    std::lock_guard lock(mutex_);
    if (now - last_sweep_at_ >= policy_.window_ms) {
        sweep_rate_limit(buckets_, now, policy_.window_ms);
        last_sweep_at_ = now;
    }
    return hit_rate_limit(buckets_, std::string(remote_address_or_unknown), now, policy_);
}

} // namespace ostiarius::http_security
