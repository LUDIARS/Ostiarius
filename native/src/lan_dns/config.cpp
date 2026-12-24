// Domain: lan-dns-publication
#include "lan_dns/config.hpp"

#include <algorithm>
#include <set>
#include <string_view>

#include "lapilli/text.hpp"

namespace ostiarius::lan_dns {

namespace {

constexpr std::size_t kMaxHostnameLength = 253;
constexpr std::size_t kMaxLabelLength = 63;
constexpr std::size_t kZoneIdLength = 32;

std::string require(const config::Env& env, std::string_view name) {
    std::string value = lapilli::text::js_trim(env(name).value_or(""));
    if (value.empty()) throw LanDnsError(std::string(name) + " is required for LAN DNS updates");
    return value;
}

/** /^[a-z0-9](?:[a-z0-9-]{0,61}[a-z0-9])?$/ */
bool is_label(std::string_view label) {
    const auto is_alnum = [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'); };
    return !label.empty() && label.size() <= kMaxLabelLength && is_alnum(label.front()) && is_alnum(label.back()) &&
           std::all_of(label.begin(), label.end(), [&](char c) { return is_alnum(c) || c == '-'; });
}

bool is_public_hostname(const std::string& hostname) {
    const auto labels = lapilli::text::split(hostname, '.');
    return hostname.size() <= kMaxHostnameLength && labels.size() >= 2 && std::all_of(labels.begin(), labels.end(), [](const auto& label) { return is_label(label); });
}

bool is_zone_id(const std::string& id) {
    return id.size() == kZoneIdLength && std::all_of(id.begin(), id.end(), [](char c) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
    });
}

} // namespace

std::optional<Config> load_config(const config::Env& env) {
    const std::string mode = env("OSTIARIUS_LAN_DNS_MODE").value_or("off");
    if (mode == "off") return std::nullopt;
    if (mode != "cloudflare") throw LanDnsError("Invalid OSTIARIUS_LAN_DNS_MODE");
    Config out;
    out.hostname = lapilli::text::ascii_lower(require(env, "OSTIARIUS_LAN_HOSTNAME"));
    if (!is_public_hostname(out.hostname)) throw LanDnsError("Invalid OSTIARIUS_LAN_HOSTNAME");
    out.zone_id = require(env, "OSTIARIUS_LAN_DNS_ZONE_ID");
    if (!is_zone_id(out.zone_id)) throw LanDnsError("Invalid OSTIARIUS_LAN_DNS_ZONE_ID");
    out.api_token = require(env, "CLOUDFLARE_DNS_API_TOKEN");
    out.interface_name = require(env, "OSTIARIUS_LAN_DNS_INTERFACE");
    return out;
}

std::string select_address(const std::string& interface_name, const std::vector<net::InterfaceAddress>& interfaces) {
    std::set<std::string> addresses;
    for (const auto& entry : interfaces) {
        if (entry.name == interface_name && !entry.internal && entry.is_ipv4 && net::is_rfc1918_ipv4(entry.address)) addresses.insert(entry.address);
    }
    if (addresses.size() != 1) throw LanDnsError("LAN DNS interface must have exactly one private IPv4 address");
    return *addresses.begin();
}

} // namespace ostiarius::lan_dns
