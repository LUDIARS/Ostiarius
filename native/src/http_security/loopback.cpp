// Domain: lan-http-security
#include "http_security/loopback.hpp"

#include <string>

#include "lapilli/text.hpp"

namespace ostiarius::http_security {

bool is_loopback_address(std::optional<std::string_view> address) {
    if (!address || address->empty()) return false;
    // TS: address.trim().toLowerCase().replace(/^\[/, '').replace(/\]$/, '')。比べる相手は ASCII だけなので
    // 小文字化も ASCII で足りる (ASCII でない文字が残れば TS でも false)。
    std::string normalized = lapilli::text::ascii_lower(lapilli::text::js_trim(*address));
    if (!normalized.empty() && normalized.front() == '[') normalized.erase(0, 1);
    if (!normalized.empty() && normalized.back() == ']') normalized.pop_back();
    const std::string without_zone = normalized.substr(0, normalized.find('%'));
    if (without_zone == "::1") return true;
    std::string_view candidate = without_zone;
    if (lapilli::text::starts_with(candidate, "::ffff:")) candidate.remove_prefix(7);
    const auto octets = lapilli::text::split(candidate, '.');
    if (octets.size() != 4) return false;
    for (const auto& octet : octets) {
        // /^\d{1,3}$/ かつ Number(octet) <= 255
        if (octet.empty() || octet.size() > 3) return false;
        int value = 0;
        for (const char c : octet) {
            if (c < '0' || c > '9') return false;
            value = value * 10 + (c - '0');
        }
        if (value > 255) return false;
    }
    return octets[0] == "127";
}

} // namespace ostiarius::http_security
