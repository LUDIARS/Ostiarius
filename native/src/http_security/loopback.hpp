// Domain: lan-http-security
#pragma once
// server/loopback.ts の移植。同一ホスト (loopback) からの接続かの判定。
// プロキシヘッダは見ない (LAN 内の端末が loopback を名乗れてしまうため)。

#include <optional>
#include <string_view>

namespace ostiarius::http_security {

/** IPv4 / IPv6 の loopback (127.0.0.0/8、::1、IPv4-mapped) なら true。角括弧と zone id は落として比べる。 */
bool is_loopback_address(std::optional<std::string_view> address);

} // namespace ostiarius::http_security
