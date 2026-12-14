#include "http_security/host_allowlist.hpp"

// OS ごとの include は先に置く (augur inject は最後の #include の後に契約の include を足すので、
// 最後の #include を #ifdef の外にしておく)。
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#else
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#endif

#include <cstring>

#include "http_security/nonce.hpp"
#include "contracts/contract_runtime.hpp" /* augur-inject:import:20f298ab */
#include "../contracts/is_allowed_host.hpp" /* augur-inject:contract-predicate:5aa46e6a */

namespace ostiarius::http_security {

namespace {

const char* const kLoopbackNames[] = {"localhost", "127.0.0.1", "[::1]"};

// JavaScript の \s と String#trim の空白のうち latin1 に入るもの。
bool is_latin1_space(unsigned char c) { return (c >= 0x09 && c <= 0x0D) || c == 0x20 || c == 0xA0; }
bool is_digit(unsigned char c) { return c >= '0' && c <= '9'; }

unsigned lower_code_point(unsigned cp) {
    if (cp >= 'A' && cp <= 'Z') return cp + 0x20;
    if (cp >= 0xC0 && cp <= 0xDE && cp != 0xD7) return cp + 0x20;
    switch (cp) {
    case 0x0178: return 0xFF;   // Ÿ -> ÿ
    case 0x1E9E: return 0xDF;   // ẞ -> ß
    case 0x212A: return 'k';    // KELVIN SIGN -> k
    case 0x212B: return 0xE5;   // ANGSTROM SIGN -> å
    default: return cp;
    }
}

void append_utf8(std::string& out, unsigned cp) {
    if (cp < 0x80) {
        out.push_back(static_cast<char>(cp));
    } else if (cp < 0x800) {
        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

// latin1 のバイト列を toLowerCase して UTF-8 で返す。
std::string lower_latin1_to_utf8(std::string_view latin1) {
    std::string out;
    out.reserve(latin1.size());
    for (const char ch : latin1) append_utf8(out, lower_code_point(static_cast<unsigned char>(ch)));
    return out;
}

std::string_view trim_latin1(std::string_view text) {
    while (!text.empty() && is_latin1_space(static_cast<unsigned char>(text.front()))) text.remove_prefix(1);
    while (!text.empty() && is_latin1_space(static_cast<unsigned char>(text.back()))) text.remove_suffix(1);
    return text;
}

// (?::(\d+))?$ の部分。rest は名前の直後から末尾まで。
std::optional<std::string> optional_port(std::string_view rest) {
    if (rest.empty()) return std::string();
    if (rest.front() != ':' || rest.size() < 2) return std::nullopt;
    for (std::size_t i = 1; i < rest.size(); ++i) {
        if (!is_digit(static_cast<unsigned char>(rest[i]))) return std::nullopt;
    }
    return std::string(rest.substr(1));
}

} // namespace

std::string lower_host_name(std::string_view utf8) {
    std::string out;
    out.reserve(utf8.size());
    std::size_t i = 0;
    while (i < utf8.size()) {
        const auto lead = static_cast<unsigned char>(utf8[i]);
        std::size_t length = lead < 0x80 ? 1 : lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : lead >= 0xC0 ? 2 : 1;
        if (i + length > utf8.size()) length = 1;
        unsigned cp = lead;
        if (length == 2) cp = ((lead & 0x1Fu) << 6) | (static_cast<unsigned char>(utf8[i + 1]) & 0x3Fu);
        if (length == 3) {
            cp = ((lead & 0x0Fu) << 12) | ((static_cast<unsigned char>(utf8[i + 1]) & 0x3Fu) << 6) |
                 (static_cast<unsigned char>(utf8[i + 2]) & 0x3Fu);
        }
        const unsigned lowered = length == 4 ? cp : lower_code_point(cp);
        if (lowered == cp || (length == 1 && lead >= 0x80)) {
            out.append(utf8.substr(i, length));
        } else {
            append_utf8(out, lowered);
        }
        i += length;
    }
    return out;
}

std::optional<HostParts> split_host(std::string_view host) {
    // /^\[([^\]]+)\](?::(\d+))?$/
    if (!host.empty() && host.front() == '[') {
        const auto close = host.find(']');
        if (close != std::string_view::npos && close > 1) {
            if (auto port = optional_port(host.substr(close + 1))) {
                return HostParts{"[" + lower_latin1_to_utf8(host.substr(1, close - 1)) + "]", std::move(*port)};
            }
        }
    }
    // /^([^:\s]+)(?::(\d+))?$/
    std::size_t end = 0;
    while (end < host.size() && host[end] != ':' && !is_latin1_space(static_cast<unsigned char>(host[end]))) ++end;
    if (end == 0) return std::nullopt;
    auto port = optional_port(host.substr(end));
    if (!port) return std::nullopt;
    return HostParts{lower_latin1_to_utf8(host.substr(0, end)), std::move(*port)};
}

bool is_allowed_host(std::optional<std::string_view> host_header, const AllowedHosts& allowed) { return ::augur::invoke_observed(::augur::ContractSpec{"C-16", "6a25d237", "src/http_security/host_allowlist.cpp:127"}, ostiarius::contracts::is_allowed_host_checks, [&]() -> bool { /* augur-inject:contract-wrap:6a25d237 */
    if (!host_header || host_header->empty()) return false;
    const auto parsed = split_host(trim_latin1(*host_header));
    if (!parsed || allowed.names.find(parsed->name) == allowed.names.end()) return false;
    if (parsed->port.empty() || parsed->port == std::to_string(allowed.port)) return true;
    for (const auto port : allowed.additional_ports) {
        if (parsed->port == std::to_string(port)) return true;
    }
    return false;
}, host_header, allowed); /* augur-inject:contract-end:6a25d237 */ }

std::vector<std::string> local_ipv4_addresses() {
    std::vector<std::string> out;
#ifdef _WIN32
    ULONG size = 16 * 1024;
    std::vector<unsigned char> buffer;
    ULONG result = ERROR_BUFFER_OVERFLOW;
    for (int attempt = 0; attempt < 4 && result == ERROR_BUFFER_OVERFLOW; ++attempt) {
        buffer.resize(size);
        result = GetAdaptersAddresses(AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER,
                                      nullptr, reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data()), &size);
    }
    if (result != NO_ERROR) return out;
    for (auto* adapter = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data()); adapter; adapter = adapter->Next) {
        // libuv (Node) と同じく、up でないものと loopback (internal) を除く。
        if (adapter->OperStatus != IfOperStatusUp || adapter->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
        for (auto* unicast = adapter->FirstUnicastAddress; unicast; unicast = unicast->Next) {
            const auto* sa = unicast->Address.lpSockaddr;
            if (!sa || sa->sa_family != AF_INET) continue;
            char text[INET_ADDRSTRLEN] = {};
            const auto* in = reinterpret_cast<const sockaddr_in*>(sa);
            if (inet_ntop(AF_INET, &in->sin_addr, text, sizeof text)) out.emplace_back(text);
        }
    }
#else
    ifaddrs* list = nullptr;
    if (getifaddrs(&list) != 0) return out;
    for (auto* entry = list; entry; entry = entry->ifa_next) {
        // libuv (Node) と同じく、UP かつ RUNNING でないものと loopback (internal) を除く。
        if (!entry->ifa_addr || entry->ifa_addr->sa_family != AF_INET) continue;
        if (!(entry->ifa_flags & IFF_UP) || !(entry->ifa_flags & IFF_RUNNING) || (entry->ifa_flags & IFF_LOOPBACK)) continue;
        char text[INET_ADDRSTRLEN] = {};
        const auto* in = reinterpret_cast<const sockaddr_in*>(entry->ifa_addr);
        if (inet_ntop(AF_INET, &in->sin_addr, text, sizeof text)) out.emplace_back(text);
    }
    freeifaddrs(list);
#endif
    return out;
}

AllowedHostsResolver::AllowedHostsResolver(HostAllowlistOptions options) : options_(std::move(options)) {
    if (!options_.detect_addresses) options_.detect_addresses = local_ipv4_addresses;
    if (!options_.now) options_.now = system_now_ms;
}

AllowedHosts AllowedHostsResolver::operator()() {
    std::lock_guard lock(mutex_);
    if (cached_ && options_.now() < expires_at_) return *cached_;
    AllowedHosts value;
    for (const char* name : kLoopbackNames) value.names.emplace(name);
    for (auto& address : options_.detect_addresses()) value.names.emplace(std::move(address));
    if (!options_.lan_hostname.empty()) value.names.emplace(lower_host_name(options_.lan_hostname));
    value.port = options_.port;
    value.additional_ports = options_.additional_ports;
    cached_ = std::move(value);
    expires_at_ = options_.now() + kRefreshMs;
    return *cached_;
}

} // namespace ostiarius::http_security
