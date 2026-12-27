// Domain: credential-cache
#pragma once
// server/identity-session-store.ts の移植。kiosk 用の短命セッション。外部状態を持たず、再起動時は安全に失効する。

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>

#include "http_security/nonce.hpp"

namespace ostiarius::kiosk {

enum class IdentityState { idle, scanning, challenging, issued, fallback };
std::string_view to_string(IdentityState state) noexcept;

struct IdentitySession {
    std::int64_t expires_at = 0;
    IdentityState state = IdentityState::idle;
    /** passkey | face | face_passive | staff_override。まだなら nullopt。 */
    std::optional<std::string> method;
};

/** 実行権 (server::Turn) を持って呼ぶ。 */
class IdentitySessionStore {
public:
    explicit IdentitySessionStore(std::int64_t ttl_ms = 60'000, http_security::Clock now = http_security::system_now_ms)
        : ttl_ms_(ttl_ms), now_(std::move(now)) {}

    struct Created {
        std::string session_id;
        std::int64_t expires_at = 0;
    };
    Created create();
    /** 期限切れなら捨てて nullptr。次の変更まで有効。 */
    const IdentitySession* get(const std::string& session_id);
    /** 有効な操作を受けたセッションだけ TTL を延ばす。状態ポーリングでは延ばさない。 */
    bool touch(const std::string& session_id);
    /** パスキーで確認済みにする。 */
    bool issue(const std::string& session_id) { return transition(session_id, IdentityState::issued, "passkey"); }
    bool transition(const std::string& session_id, IdentityState state, std::optional<std::string> method = std::nullopt);

private:
    IdentitySession* find(const std::string& session_id);

    std::int64_t ttl_ms_;
    http_security::Clock now_;
    std::unordered_map<std::string, IdentitySession> sessions_;
};

} // namespace ostiarius::kiosk
