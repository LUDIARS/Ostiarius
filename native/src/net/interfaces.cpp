// Domain: lan-https-endpoint
#include "net/interfaces.hpp"

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#else
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>

#include "lapilli/text.hpp"

namespace ostiarius::net {

namespace {

constexpr const char* kProbeAddress = "1.1.1.1";
constexpr unsigned short kProbePort = 53;

// ソケット API の sockaddr は、sa_family が示す型の先頭を指す (POSIX / Winsock の決まり)。読み替えはここだけで行う (§C2.5)。
const in_addr& ipv4_of(const sockaddr* address) {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): sa_family が AF_INET のときだけ呼ぶ (§C2.5)
    return reinterpret_cast<const sockaddr_in*>(address)->sin_addr;
}

const in6_addr& ipv6_of(const sockaddr* address) {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): sa_family が AF_INET6 のときだけ呼ぶ (§C2.5)
    return reinterpret_cast<const sockaddr_in6*>(address)->sin6_addr;
}

const sockaddr* generic_address(const sockaddr_in& address) {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): ソケット API は sockaddr* で受け取る (§C2.5)
    return reinterpret_cast<const sockaddr*>(&address);
}

std::string address_text(const sockaddr* address) {
    std::array<char, INET6_ADDRSTRLEN> text{};
    const void* source = address->sa_family == AF_INET ? static_cast<const void*>(&ipv4_of(address)) : static_cast<const void*>(&ipv6_of(address));
    return inet_ntop(address->sa_family, source, text.data(), static_cast<socklen_t>(text.size())) ? std::string(text.data()) : std::string();
}

bool is_ip(const sockaddr* address) { return address && (address->sa_family == AF_INET || address->sa_family == AF_INET6); }

#ifdef _WIN32

std::string narrow(const wchar_t* text) {
    static_assert(sizeof(wchar_t) == sizeof(char16_t));
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): Windows の wchar_t は UTF-16 (§C2.5)
    return lapilli::text::to_utf8(reinterpret_cast<const char16_t*>(text));
}

void append_interfaces(std::vector<InterfaceAddress>& out) {
    ULONG size = 16 * 1024;
    std::vector<unsigned char> buffer;
    const auto adapters = [&buffer] {
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): GetAdaptersAddresses はバイトの領域に構造体を並べて書く (§C2.5)
        return reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data());
    };
    ULONG result = ERROR_BUFFER_OVERFLOW;
    for (int attempt = 0; attempt < 4 && result == ERROR_BUFFER_OVERFLOW; ++attempt) {
        buffer.resize(size);
        result = GetAdaptersAddresses(AF_UNSPEC, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER, nullptr,
                                      adapters(), &size);
    }
    if (result != NO_ERROR) return;
    for (const auto* adapter = adapters(); adapter; adapter = adapter->Next) {
        if (adapter->OperStatus != IfOperStatusUp) continue;
        for (auto* unicast = adapter->FirstUnicastAddress; unicast; unicast = unicast->Next) {
            const auto* address = unicast->Address.lpSockaddr;
            if (!is_ip(address)) continue;
            out.push_back({narrow(adapter->FriendlyName), address_text(address), address->sa_family == AF_INET,
                           adapter->IfType == IF_TYPE_SOFTWARE_LOOPBACK, unicast->OnLinkPrefixLength});
        }
    }
}

using Socket = SOCKET;
constexpr Socket kNoSocket = INVALID_SOCKET;
void close_socket(Socket fd) { closesocket(fd); }

#else

int prefix_length(const sockaddr* mask) {
    if (!is_ip(mask)) return 0;
    if (mask->sa_family == AF_INET) return std::popcount(std::uint32_t{ipv4_of(mask).s_addr});
    int bits = 0;
    for (const std::uint8_t byte : ipv6_of(mask).s6_addr) bits += std::popcount(byte);
    return bits;
}

void append_interfaces(std::vector<InterfaceAddress>& out) {
    ifaddrs* list = nullptr;
    if (getifaddrs(&list) != 0) return;
    for (const auto* entry = list; entry; entry = entry->ifa_next) {
        if (!is_ip(entry->ifa_addr) || !(entry->ifa_flags & IFF_UP) || !(entry->ifa_flags & IFF_RUNNING)) continue;
        out.push_back({entry->ifa_name, address_text(entry->ifa_addr), entry->ifa_addr->sa_family == AF_INET,
                       (entry->ifa_flags & IFF_LOOPBACK) != 0, prefix_length(entry->ifa_netmask)});
    }
    freeifaddrs(list);
}

using Socket = int;
constexpr Socket kNoSocket = -1;
void close_socket(Socket fd) { close(fd); }

#endif

} // namespace

std::vector<InterfaceAddress> network_interfaces() {
    std::vector<InterfaceAddress> found;
    append_interfaces(found);
    std::vector<InterfaceAddress> out;
    for (auto& entry : found) {
        const auto last = std::find_if(out.rbegin(), out.rend(), [&](const auto& item) { return item.name == entry.name; });
        out.insert(last == out.rend() ? out.end() : last.base(), std::move(entry));
    }
    return out;
}

bool is_rfc1918_ipv4(std::string_view address) {
    in_addr parsed{};
    if (inet_pton(AF_INET, std::string(address).c_str(), &parsed) != 1) return false;
    const std::uint32_t value = ntohl(parsed.s_addr);
    return (value >> 24) == 10 || (value >> 20) == 0xAC1 || (value >> 16) == 0xC0A8;
}

std::string default_route_ipv4() {
    const Socket fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd == kNoSocket) return {};
    sockaddr_in target{};
    target.sin_family = AF_INET;
    target.sin_port = htons(kProbePort);
    inet_pton(AF_INET, kProbeAddress, &target.sin_addr);
    sockaddr_in local{};
    socklen_t length = sizeof local;
    const bool ok = connect(fd, generic_address(target), sizeof target) == 0 &&
                    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): getsockname は sockaddr* に書く (§C2.5)
                    getsockname(fd, reinterpret_cast<sockaddr*>(&local), &length) == 0;
    close_socket(fd);
    return ok ? address_text(generic_address(local)) : std::string();
}

} // namespace ostiarius::net
