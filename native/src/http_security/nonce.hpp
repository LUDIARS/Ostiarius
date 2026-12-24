// Domain: lan-http-security
#pragma once
// server/challenge-store.ts と server/http-security/request-nonce.ts の移植。
// challenge / 要求 nonce の短命 in-memory ストア (TTL 付き・consume で 1 回だけ)。単一ゲートウェイ前提。
//
//   POST /api/lan/nonce  -> { nonce, expiresAt }   (応答は no-store)
//   以後の要求に `x-ostiarius-nonce: <nonce>` を付ける。サーバは受け取った時点で消費する (C-19)。

#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>

namespace ostiarius::http_security {

using Clock = std::function<std::int64_t()>;

/** Date.now() (ms)。 */
std::int64_t system_now_ms();

inline constexpr std::string_view kRequestNonceHeader = "x-ostiarius-nonce";
inline constexpr std::string_view kRequestNoncePath = "/api/lan/nonce";
inline constexpr std::int64_t kRequestNonceTtlMs = 3 * 60'000;

/** challenge 値そのものをキーにする (concurrent な begin を許す)。 */
// Thread-safety: thread-safe。
class ChallengeStore {
public:
    explicit ChallengeStore(std::int64_t ttl_ms, Clock now = system_now_ms);
    /** 失効時刻 (ms) を返す。 */
    std::int64_t put(const std::string& challenge);
    /** 存在し未失効なら true。1 回で消費する (replay 防止)。 */
    bool consume(const std::string& challenge);
    /** 失効済みエントリを掃除する。 */
    void sweep();

private:
    std::int64_t ttl_ms_;
    Clock now_;
    std::mutex mutex_;
    std::unordered_map<std::string, std::int64_t> expires_at_;
};

struct IssuedNonce {
    std::string nonce;
    std::int64_t expires_at = 0;
};

/** 発行済みで未使用の nonce を持つストア。ChallengeStore に「残っているか」を足したもの。 */
// Thread-safety: thread-safe。
class RequestNonceStore {
public:
    explicit RequestNonceStore(std::int64_t ttl_ms = kRequestNonceTtlMs, Clock now = system_now_ms);
    /** 32 バイトの乱数 (base64url)。 */
    IssuedNonce issue();
    /** 1 回だけ true。期限切れ・未発行・使用済みは false。 */
    bool consume(const std::string& nonce);
    bool is_outstanding(const std::string& nonce);

private:
    ChallengeStore store_;
    Clock now_;
    std::mutex mutex_;
    std::unordered_map<std::string, std::int64_t> outstanding_;
};

enum class RequestNonceOutcome { accepted, missing, rejected };

/** nonce を検査して消費する (C-19)。ヘッダが無いか空なら missing。 */
RequestNonceOutcome consume_request_nonce(RequestNonceStore& store, std::optional<std::string_view> nonce);

/** "accepted" / "missing" / "rejected" */
std::string_view to_string(RequestNonceOutcome value) noexcept;

} // namespace ostiarius::http_security
