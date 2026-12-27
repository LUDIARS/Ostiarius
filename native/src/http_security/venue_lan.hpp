// Domain: lan-http-security
#pragma once
// server/cocoiru-lan.ts の移植。運用者が選んだ会場のインタフェースに届き、相手が同じサブネットに居る接続だけを「会場の LAN」と認める。
// VPN など他のインタフェースから届いた要求と、中継された要求は認めない。端末が名乗る SSID などは見ない。

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "net/interfaces.hpp"

namespace ostiarius::http_security {

struct ConnectionEnds {
    bool forwarded = false;
    std::optional<std::string> remote_address;
    /** 受けたこちら側。 */
    std::optional<std::string> local_address;
};

using InterfacesNow = std::function<std::vector<net::InterfaceAddress>()>;

bool is_on_venue_lan(const ConnectionEnds& ends, std::string_view interface_name, const InterfacesNow& interfaces = net::network_interfaces);

} // namespace ostiarius::http_security
