// Domain: lan-dns-publication
#pragma once
// server/lan-dns/config.ts・address.ts の移植。起動時に会場の LAN アドレスを公開 DNS へ載せる設定。

#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "config/env.hpp"
#include "net/interfaces.hpp"

namespace ostiarius::lan_dns {

class LanDnsError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

struct Config {
    std::string hostname;
    std::string zone_id;
    std::string api_token;
    std::string interface_name;
};

/** OSTIARIUS_LAN_DNS_MODE が off (既定) なら nullopt。設定が足りない・不正なら LanDnsError。 */
std::optional<Config> load_config(const config::Env& env);

/** 名指しされたインタフェースの private IPv4。1 つに決まらなければ LanDnsError (Wi-Fi・VPN・仮想の口から推測しない)。 */
std::string select_address(const std::string& interface_name, const std::vector<net::InterfaceAddress>& interfaces);

} // namespace ostiarius::lan_dns
