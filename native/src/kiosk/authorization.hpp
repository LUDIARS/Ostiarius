// Domain: checkin-verification
#pragma once
// server/kiosk-authorization.ts の移植。共有 token を短命 cookie に交換して kiosk API を認可する。
//
// - 同一ホスト (loopback) で中継ヘッダの無い接続は token 無しで通す (kiosk 本体)。
// - LAN の別端末は TLS 接続のときだけ token / cookie を受ける。平文 HTTP では使えない。

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>

#include "http_security/nonce.hpp"
#include "http_security/transport.hpp"
#include "server/message.hpp"

namespace ostiarius::kiosk {

enum class TokenExchangeDecision { allowed, secure_transport_required };
std::string_view to_string(TokenExchangeDecision value) noexcept;

/** 共有 token を cookie へ交換してよい転送路か (C-21)。平文の LAN では token 自体が盗聴できる。 */
TokenExchangeDecision kiosk_token_exchange_decision(http_security::TransportClass transport);

enum class SessionResult { established, unauthorized, secure_transport_required };

/** 実行権 (server::Turn) を持って呼ぶ。 */
class Authorization {
public:
    static constexpr std::int64_t kSessionTtlMs = 60 * 60 * 1000;

    /** shared_token が空白だけなら std::invalid_argument (起動を止める)。 */
    explicit Authorization(std::string shared_token, http_security::Clock now = http_security::system_now_ms);

    bool is_authorized(const server::Request& request);

    struct Established {
        SessionResult result = SessionResult::unauthorized;
        /** established のときの Set-Cookie。 */
        std::string set_cookie;
    };
    /** `x-ostiarius-kiosk` の token を確かめて、短命の cookie を発行する。 */
    Established establish_browser_session(const server::Request& request);

private:
    std::string shared_token_;
    http_security::Clock now_;
    std::unordered_map<std::string, std::int64_t> expires_at_;
};

} // namespace ostiarius::kiosk
