// Domain: lan-https-endpoint
#pragma once
// server/tls-config.ts と server/lan-https-port.ts の移植。
// OSTIARIUS_TLS_MODE=required のときだけ、必要な 3 値 (LAN ホスト名・証明書 PEM・秘密鍵 PEM) を fail-fast で検証する。
// 証明書は server/acme の CLI が発行し、運用者が Infisical に登録したものを受け取る。

#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>

#include "config/env.hpp"

namespace ostiarius::config {

class TlsConfigError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

struct TlsConfig {
    bool enabled = false;
    std::string hostname;
    std::string certificate_pem;
    std::string private_key_pem;
    bool operator==(const TlsConfig&) const = default;
};

/** OSTIARIUS_TLS_MODE (off | required)。不正・不足は TlsConfigError。 */
TlsConfig resolve_tls_config(const Env& env);

/** RFC 1123 の DNS ホスト名 (scheme・port・path なし、253 文字まで、label は 63 文字まで)。 */
bool is_dns_hostname(std::string_view text);

/** OSTIARIUS_LAN_HTTPS_PORT: localhost の HTTP origin を残したまま LAN 向けに HTTPS を別 port で待ち受ける。
 *  未設定 (空白のみ含む) なら nullopt。TLS 無効・不正・範囲外・主 port と同じなら TlsConfigError。 */
std::optional<std::int64_t> resolve_lan_https_port(std::optional<std::string_view> value, double primary_port,
                                                   bool tls_enabled);

} // namespace ostiarius::config
