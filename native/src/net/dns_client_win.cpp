// Domain: lan-dns-publication
#include <winsock2.h>
#include <iphlpapi.h>

#include <string>
#include <vector>

#include "net/dns_client.hpp"
#include "net/dns_platform.hpp"

namespace ostiarius::net {

int detail::poll_one(portus::socket_t fd, short events, int timeout_ms) {
    WSAPOLLFD item{static_cast<SOCKET>(fd), events, 0};
    return WSAPoll(&item, 1, timeout_ms);
}

std::vector<std::string> system_dns_servers() {
    ULONG size = 0;
    if (GetNetworkParams(nullptr, &size) != ERROR_BUFFER_OVERFLOW) return {};
    std::vector<unsigned char> buffer(size);
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): GetNetworkParams はバイトの領域に構造体を並べて書く (§C2.5)
    auto* info = reinterpret_cast<FIXED_INFO*>(buffer.data());
    if (GetNetworkParams(info, &size) != NO_ERROR) return {};
    std::vector<std::string> out;
    for (const IP_ADDR_STRING* item = &info->DnsServerList; item; item = item->Next) {
        if (item->IpAddress.String[0] != '\0') out.emplace_back(item->IpAddress.String);
    }
    return out;
}

} // namespace ostiarius::net
