// Domain: lan-http-security
#include "http_security/venue_lan.hpp"

#include <algorithm>
#include <array>
#include <cstdint>

#include "http_security/lan_guard.hpp"
#include "lapilli/text.hpp"

#ifdef _WIN32
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#endif

namespace ostiarius::http_security {

namespace {

/** IPv4 射影の接頭辞とゾーン ID を除く。 */
std::string normalize(std::string_view address) {
    constexpr std::string_view kMapped = "::ffff:";
    if (address.size() >= kMapped.size() && lapilli::text::ascii_iequals(address.substr(0, kMapped.size()), kMapped)) {
        address.remove_prefix(kMapped.size());
    }
    return std::string(address.substr(0, address.find('%')));
}

struct AddressBits {
    std::array<std::uint8_t, 16> bytes{};
    /** 4 か 16。 */
    int size = 0;
};

std::optional<AddressBits> parse_address(const std::string& text) {
    AddressBits out;
    if (inet_pton(AF_INET, text.c_str(), out.bytes.data()) == 1) out.size = 4;
    else if (inet_pton(AF_INET6, text.c_str(), out.bytes.data()) == 1) out.size = 16;
    else return std::nullopt;
    return out;
}

bool share_prefix(const AddressBits& left, const AddressBits& right, int prefix_length) {
    if (left.size != right.size || prefix_length < 1 || prefix_length > left.size * 8) return false;
    const auto whole = static_cast<std::ptrdiff_t>(prefix_length / 8);
    if (!std::equal(left.bytes.begin(), left.bytes.begin() + whole, right.bytes.begin())) return false;
    const int rest = prefix_length % 8;
    if (rest == 0) return true;
    const auto index = static_cast<std::size_t>(whole);
    return ((left.bytes[index] ^ right.bytes[index]) >> (8 - rest)) == 0;
}

} // namespace

bool is_on_venue_lan(const ConnectionEnds& ends, std::string_view interface_name, const InterfacesNow& interfaces) {
    if (ends.forwarded || !ends.remote_address || !ends.local_address) return false;
    const std::string remote = normalize(*ends.remote_address);
    const std::string local = normalize(*ends.local_address);
    if (!is_private_address(remote) || !is_private_address(local)) return false;
    const auto remote_bits = parse_address(remote);
    const auto local_bits = parse_address(local);
    if (!remote_bits || !local_bits) return false;
    const auto entries = interfaces();
    return std::any_of(entries.begin(), entries.end(), [&](const net::InterfaceAddress& entry) {
        return entry.name == interface_name && !entry.internal && normalize(entry.address) == local &&
               share_prefix(*local_bits, *remote_bits, entry.prefix_length);
    });
}

} // namespace ostiarius::http_security
