// Domain: lan-http-security
#pragma once
// server/face/lan-guard.ts の移植。写真・テンプレートを施設 LAN 内に限る認可境界。
// 接続元が loopback / private range で、中継を示すヘッダが無いこと。アドレスが取れなければ通さない (fail-closed)。

#include <optional>
#include <string_view>

#include "http_security/transport.hpp"

namespace ostiarius::http_security {

/** RFC1918 / リンクローカル / ユニークローカル / loopback なら true。 */
bool is_private_address(std::optional<std::string_view> address);

/** LAN 内か (createLanGuard)。 */
bool is_lan(const TransportFacts& facts);

/** LAN 内 かつ 転送路が TLS か loopback (createSecureLanGuard)。 */
bool is_secure_lan(const TransportFacts& facts);

} // namespace ostiarius::http_security
