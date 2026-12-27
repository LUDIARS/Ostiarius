// Domain: checkin-verification
// @spec HTTP 運用時のセキュリティ要件
#include "kiosk/authorization.hpp"

#include <stdexcept>

#include "lapilli/crypto.hpp"
#include "lapilli/text.hpp"
#include "portus/http_cookie.hpp"
#include "server/app.hpp"
#include "contracts/contract_runtime.hpp" /* augur-inject:import:e390ad1e */
#include "../contracts/kiosk_token_exchange_decision.hpp" /* augur-inject:contract-predicate:512eb1d0 */

namespace ostiarius::kiosk {

namespace {

constexpr std::string_view kTokenHeader = "x-ostiarius-kiosk";
constexpr std::string_view kSessionCookie = "ostiarius_kiosk_session";
/** cookie を送る path。kiosk 画面と kiosk 用 API (`/kiosk/identity/` と `/kiosk/mfa/` の下) だけ。 */
constexpr const char* kCookiePath = "/kiosk";

bool secrets_equal(std::string_view left, std::string_view right) {
    return lapilli::crypto::constant_time_equal(lapilli::crypto::sha256_raw(left), lapilli::crypto::sha256_raw(right));
}

http_security::TransportClass transport_of(const server::Request& request) {
    return http_security::classify_transport(server::transport_facts(request));
}

} // namespace

std::string_view to_string(TokenExchangeDecision value) noexcept {
    return value == TokenExchangeDecision::allowed ? "allowed" : "secure_transport_required";
}

TokenExchangeDecision kiosk_token_exchange_decision(http_security::TransportClass transport) { return ::augur::invoke_observed(::augur::ContractSpec{"C-21", "809c7178", "src/kiosk/authorization.cpp:35"}, ostiarius::contracts::kiosk_token_exchange_decision_checks, [&]() -> TokenExchangeDecision { /* augur-inject:contract-wrap:809c7178 */
    return transport == http_security::TransportClass::insecure ? TokenExchangeDecision::secure_transport_required
                                                                : TokenExchangeDecision::allowed;
}, transport); /* augur-inject:contract-end:809c7178 */ }

Authorization::Authorization(std::string shared_token, http_security::Clock now)
    : shared_token_(std::move(shared_token)), now_(std::move(now)) {
    if (lapilli::text::js_trim(shared_token_).empty()) throw std::invalid_argument("OSTIARIUS_KIOSK_TOKEN is required");
}

bool Authorization::is_authorized(const server::Request& request) {
    const auto transport = transport_of(request);
    // kiosk 本体のブラウザはアドレスバーから任意ヘッダを送れないので、同一ホストは token 無しで通す。
    if (transport == http_security::TransportClass::loopback) return true;
    if (transport != http_security::TransportClass::tls) return false;

    const auto token = request.header(kTokenHeader);
    if (token && !token->empty() && secrets_equal(*token, shared_token_)) return true;

    const auto session_id = portus::get_cookie(request.headers, kSessionCookie);
    if (!session_id || session_id->empty()) return false;
    const auto it = expires_at_.find(*session_id);
    if (it == expires_at_.end()) return false;
    if (it->second > now_()) return true;
    expires_at_.erase(it);
    return false;
}

Authorization::Established Authorization::establish_browser_session(const server::Request& request) {
    const auto transport = transport_of(request);
    if (kiosk_token_exchange_decision(transport) != TokenExchangeDecision::allowed) {
        return {SessionResult::secure_transport_required, {}};
    }
    const auto token = request.header(kTokenHeader);
    if (!token || token->empty() || !secrets_equal(*token, shared_token_)) return {SessionResult::unauthorized, {}};

    const std::int64_t now = now_();
    std::erase_if(expires_at_, [now](const auto& entry) { return entry.second <= now; });
    const std::string session_id = lapilli::crypto::base64url_encode(lapilli::crypto::random_bytes(32));
    expires_at_.insert_or_assign(session_id, now + kSessionTtlMs);

    portus::SetCookieOptions cookie;
    cookie.max_age = kSessionTtlMs / 1000;
    cookie.path = kCookiePath;
    cookie.http_only = true;
    cookie.secure = transport == http_security::TransportClass::tls;
    cookie.same_site = portus::CookieSameSite::strict;
    return {SessionResult::established, portus::set_cookie_header(kSessionCookie, session_id, cookie)};
}

} // namespace ostiarius::kiosk
