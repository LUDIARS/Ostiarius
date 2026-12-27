// Domain: lan-http-security
#pragma once
// server/http-security/security-headers.ts と secure-context.ts の移植
// (spec/feature/lan-https-and-lan-url.md §8、C-20)。
//
// - CSP: default-src 'self'。inline script は応答ごとの nonce でだけ許す ('unsafe-inline' を使わない)。
// - X-Frame-Options: DENY / X-Content-Type-Options: nosniff / Referrer-Policy: no-referrer。
// - Cache-Control: 応答が自分で決めていなければ no-store。

#include <array>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ostiarius::http_security {

using HeaderList = std::vector<std::pair<std::string, std::string>>;

/** 要求ごとの CSP nonce (16 バイトの乱数、base64)。HTML の `<script nonce>` と CSP で同じ値を使う。 */
std::string new_script_nonce();

/** 防御ヘッダ一式 (C-20)。順序も Node 版と同じ。 */
HeaderList build_security_headers(std::string_view nonce);

/** 応答に cache-control が無ければこれを付ける。 */
inline constexpr std::string_view kDefaultCacheControl = "no-store";

/** secure context (HTTPS か localhost) でしか動かない手段。 */
inline constexpr std::array<std::string_view, 2> kSecureContextMethods = {"passkey", "camera"};

/** secure context でない画面で案内する文言。 */
extern const std::string_view kInsecureContextGuidance;

/** `data-requires-secure-context` を隠し `data-insecure-context-guidance` に案内を入れるブラウザ側スクリプト。 */
std::string secure_context_script();

} // namespace ostiarius::http_security
