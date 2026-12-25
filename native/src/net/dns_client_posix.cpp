// Domain: lan-dns-publication
#include <poll.h>

#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "net/dns_client.hpp"
#include "net/dns_platform.hpp"

namespace ostiarius::net {

int detail::poll_one(portus::socket_t fd, short events, int timeout_ms) {
    pollfd item{fd, events, 0};
    return poll(&item, 1, timeout_ms);
}

std::vector<std::string> system_dns_servers() {
    std::ifstream file("/etc/resolv.conf");
    std::vector<std::string> out;
    for (std::string line; std::getline(file, line);) {
        std::istringstream words(line);
        std::string keyword;
        std::string address;
        if (words >> keyword >> address && keyword == "nameserver") out.push_back(address);
    }
    if (out.empty()) out.emplace_back("127.0.0.1");
    return out;
}

} // namespace ostiarius::net
