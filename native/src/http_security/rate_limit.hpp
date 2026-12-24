// Domain: lan-http-security
#pragma once
// server/http-security/rate-limit.ts の移植 (C-18)。LAN 向けの開始・照合系 API の IP 単位レート制限
// (メモリ上の固定窓)。単一ゲートウェイ前提なので再起動で消えてよい。

#include <cstdint>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>

namespace ostiarius::http_security {

struct RateLimitPolicy {
    std::int64_t limit = 30;
    std::int64_t window_ms = 60'000;
};

/** DEFAULT_RATE_LIMIT */
inline constexpr RateLimitPolicy kDefaultRateLimit{30, 60'000};

struct RateLimitBucket {
    std::int64_t window_started_at = 0;
    std::int64_t count = 0;
};

using RateLimitBuckets = std::unordered_map<std::string, RateLimitBucket>;

struct RateLimitResult {
    bool allowed = true;
    std::int64_t retry_after_sec = 0;
    bool operator==(const RateLimitResult&) const = default;
};

/** 1 回分の要求を数え、上限を超えたかを返す (C-18)。 */
RateLimitResult hit_rate_limit(RateLimitBuckets& buckets, const std::string& key, std::int64_t now,
                               const RateLimitPolicy& policy);

/** 窓が過ぎた bucket を捨てる。 */
void sweep_rate_limit(RateLimitBuckets& buckets, std::int64_t now, std::int64_t window_ms);

/** rateLimit middleware の状態 (bucket と掃除の間隔) を持つ。
 *  対象にするか (経路・loopback を除く) は呼び出し側が決める。アドレス不明は "unknown" の 1 bucket に入れる。 */
// Thread-safety: thread-safe。
// @spec HTTP 運用時のセキュリティ要件
class RateLimiter {
public:
    explicit RateLimiter(RateLimitPolicy policy = kDefaultRateLimit) : policy_(policy) {}
    RateLimitResult hit(std::string_view remote_address_or_unknown, std::int64_t now);

private:
    RateLimitPolicy policy_;
    std::mutex mutex_;
    RateLimitBuckets buckets_;
    std::int64_t last_sweep_at_ = 0;
};

} // namespace ostiarius::http_security
