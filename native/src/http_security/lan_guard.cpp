// Domain: lan-http-security
#include "http_security/lan_guard.hpp"

#include <string>
#include <vector>

#include "http_security/loopback.hpp"
#include "lapilli/text.hpp"

namespace ostiarius::http_security {

namespace {

std::string normalize(std::string_view address) {
    std::string text = lapilli::text::ascii_lower(lapilli::text::js_trim(address));
    if (!text.empty() && text.front() == '[') text.erase(0, 1);
    if (!text.empty() && text.back() == ']') text.pop_back();
    text = text.substr(0, text.find('%'));
    constexpr std::string_view kMapped = "::ffff:";
    return text.starts_with(kMapped) ? text.substr(kMapped.size()) : text;
}

/** `^\d{1,3}$` かつ 255 以下なら値、そうでなければ -1。 */
int octet(std::string_view text) noexcept {
    if (text.empty() || text.size() > 3) return -1;
    int value = 0;
    for (const char c : text) {
        if (c < '0' || c > '9') return -1;
        value = value * 10 + (c - '0');
    }
    return value <= 255 ? value : -1;
}

bool is_hex(char c) noexcept { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); }

/** fc00::/7 (unique local) と fe80::/10 (link local)。 */
bool is_private_v6(std::string_view text) noexcept {
    if (text.size() < 5 || text[4] != ':' || text[0] != 'f' || !is_hex(text[3])) return false;
    if (text[1] == 'c' || text[1] == 'd') return is_hex(text[2]);
    return text[1] == 'e' && (text[2] == '8' || text[2] == '9' || text[2] == 'a' || text[2] == 'b');
}

} // namespace

bool is_private_address(std::optional<std::string_view> address) {
    if (!address || address->empty()) return false;
    if (is_loopback_address(address)) return true;
    const std::string candidate = normalize(*address);
    const auto parts = lapilli::text::split(candidate, '.');
    if (parts.size() == 4) {
        const int first = octet(parts[0]);
        const int second = octet(parts[1]);
        if (first >= 0 && second >= 0 && octet(parts[2]) >= 0 && octet(parts[3]) >= 0) {
            return first == 10 || (first == 172 && second >= 16 && second <= 31) || (first == 192 && second == 168) ||
                   (first == 169 && second == 254);
        }
    }
    return is_private_v6(candidate);
}

bool is_lan(const TransportFacts& facts) {
    const auto address = facts.remote_address ? std::optional<std::string_view>(*facts.remote_address) : std::nullopt;
    return !facts.forwarded && is_private_address(address);
}

bool is_secure_lan(const TransportFacts& facts) {
    return is_lan(facts) && classify_transport(facts) != TransportClass::insecure;
}

} // namespace ostiarius::http_security
