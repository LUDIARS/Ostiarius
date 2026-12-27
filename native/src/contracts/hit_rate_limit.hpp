// Domain: lan-http-security
#pragma once
// C-18 hit_rate_limit: 要求は key の bucket に数え、窓は now を含み、上限内は通し上限超えは断って再試行時刻を返す。
#include "contracts/contract_runtime.hpp"

namespace ostiarius::contracts {
inline const auto hit_rate_limit_checks =
    augur::post_only([](const auto& result, const auto& buckets, const auto& key, const auto& now, const auto& policy) -> augur::Verdict {
        const auto it = buckets.find(key);
        if (it == buckets.end()) return augur::fail("the hit must be recorded for the key");
        const auto& bucket = it->second;
        if (bucket.window_started_at > now || now - bucket.window_started_at >= policy.window_ms) {
            return augur::fail("the bucket window must contain now");
        }
        if (result.allowed) return bucket.count <= policy.limit ? augur::pass() : augur::fail("a request above the limit was allowed");
        if (bucket.count <= policy.limit) return augur::fail("a request within the limit was rejected");
        return result.retry_after_sec >= 1 ? augur::pass() : augur::fail("a rejection must tell the client when to retry");
    });
}
