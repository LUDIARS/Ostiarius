// Domain: lan-https-endpoint
#include "net/lan_route.hpp"

#include <algorithm>
#include <array>
#include <string_view>

#include "lapilli/text.hpp"
#include "contracts/contract_runtime.hpp" /* augur-inject:import:a41ff847 */
#include "../contracts/detect_lan_base_url.hpp" /* augur-inject:contract-predicate:cbf196b1 */

namespace ostiarius::net {

namespace {

/** /(?:wi-?fi|wireless|wlan)/i */
bool is_wifi_name(std::string_view name) {
    const std::string lower = lapilli::text::ascii_lower(name);
    constexpr std::array<std::string_view, 4> kWords = {"wifi", "wi-fi", "wireless", "wlan"};
    return std::any_of(kWords.begin(), kWords.end(), [&](std::string_view word) { return lower.find(word) != std::string::npos; });
}

} // namespace

std::optional<std::string> detect_lan_ipv4(const LanRouteSources& sources) {
    auto available = sources.interfaces();
    std::erase_if(available, [](const auto& entry) { return !entry.is_ipv4 || entry.internal || !is_rfc1918_ipv4(entry.address); });
    const auto wifi = std::find_if(available.begin(), available.end(), [](const auto& entry) { return is_wifi_name(entry.name); });
    if (wifi != available.end()) return wifi->address;
    const std::string route = sources.default_route();
    if (std::any_of(available.begin(), available.end(), [&](const auto& entry) { return entry.address == route; })) return route;
    if (available.size() == 1) return available.front().address;
    return std::nullopt;
}

std::optional<std::string> detect_lan_base_url(const LanBaseUrlOptions& options) { return ::augur::invoke_observed(::augur::ContractSpec{"C-8", "01e4e308", "src/net/lan_route.cpp:34"}, ostiarius::contracts::detect_lan_base_url_checks, [&]() -> std::optional<std::string> { /* augur-inject:contract-wrap:01e4e308 */
    const auto host = options.hostname.empty() ? detect_lan_ipv4(options.sources) : std::optional<std::string>(options.hostname);
    return host ? std::optional<std::string>(options.protocol + "://" + *host + ":" + std::to_string(options.port)) : std::nullopt;
}, options); /* augur-inject:contract-end:01e4e308 */ }

std::optional<std::string> LanBaseUrlResolver::operator()() {
    const std::lock_guard lock(mutex_);
    if (is_cached_ && options_.now() < expires_at_) return value_;
    value_ = detect_lan_base_url(options_);
    expires_at_ = options_.now() + kTtlMs;
    is_cached_ = true;
    return value_;
}

} // namespace ostiarius::net
