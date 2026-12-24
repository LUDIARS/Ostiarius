// Domain: lan-dns-publication
#include "net/dns_client.hpp"

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include <algorithm>
#include <array>
#include <fstream>
#include <optional>
#include <sstream>

#include "lapilli/crypto.hpp"
#include "lapilli/text.hpp"
#include "portus/socket.hpp"

namespace ostiarius::net {

namespace {

constexpr std::size_t kHeaderBytes = 12;
constexpr std::size_t kMaxLabelBytes = 63;
constexpr std::size_t kMaxNameBytes = 255;
constexpr std::size_t kMaxReplyBytes = 65'535;
constexpr int kMaxPointers = 32;
constexpr std::uint16_t kInternetClass = 1;
constexpr std::uint16_t kRecursionDesired = 0x0100;
constexpr int kDnsPort = 53;

#ifdef _WIN32
int poll_one(portus::socket_t fd, short events, int timeout_ms) {
    WSAPOLLFD item{static_cast<SOCKET>(fd), events, 0};
    return WSAPoll(&item, 1, timeout_ms);
}
#else
int poll_one(portus::socket_t fd, short events, int timeout_ms) {
    pollfd item{fd, events, 0};
    return poll(&item, 1, timeout_ms);
}
#endif

/** 壊れた応答で範囲の外を読まない読み手。 */
class Reader {
public:
    Reader(std::string_view data, std::size_t at) : data_(data), at_(at) {}

    std::uint8_t byte() {
        require(1);
        return static_cast<std::uint8_t>(data_[at_++]);
    }
    std::uint16_t word() {
        const auto high = byte();
        return static_cast<std::uint16_t>(high << 8 | byte());
    }
    std::string_view take(std::size_t size) {
        require(size);
        const auto out = data_.substr(at_, size);
        at_ += size;
        return out;
    }
    /** 圧縮 (前の名前への参照) をほどいて読む。 */
    std::string name() {
        std::string out;
        std::size_t next = 0;
        for (int pointers = 0;;) {
            const std::uint8_t length = byte();
            if ((length & 0xC0) == 0xC0) {
                const std::size_t target = static_cast<std::size_t>(length & 0x3F) << 8 | byte();
                if (pointers++ == 0) next = at_;
                if (pointers > kMaxPointers) throw DnsError("DNS reply is malformed");
                at_ = target;
                continue;
            }
            if (length > kMaxLabelBytes) throw DnsError("DNS reply is malformed");
            if (length == 0) {
                if (pointers > 0) at_ = next;
                return out;
            }
            if (!out.empty()) out.push_back('.');
            out.append(take(length));
            if (out.size() > kMaxNameBytes) throw DnsError("DNS reply is malformed");
        }
    }
    std::size_t position() const { return at_; }

private:
    void require(std::size_t size) const {
        if (at_ > data_.size() || data_.size() - at_ < size) throw DnsError("DNS reply is malformed");
    }

    std::string_view data_;
    std::size_t at_;
};

DnsRecord read_record(Reader reader, std::size_t length, DnsType type) {
    switch (type) {
    case DnsType::a: {
        if (length != 4) throw DnsError("DNS reply is malformed");
        const auto octet = [&] { return std::to_string(reader.byte()); };
        std::string address = octet();
        for (int i = 0; i < 3; ++i) address += "." + octet();
        return {address};
    }
    case DnsType::txt: {
        DnsRecord chunks;
        for (std::size_t left = length; left > 0;) {
            const std::size_t size = reader.byte();
            if (size + 1 > left) throw DnsError("DNS reply is malformed");
            chunks.emplace_back(reader.take(size));
            left -= size + 1;
        }
        return chunks;
    }
    default: return {reader.name()};
    }
}

class Socket {
public:
    Socket(const DnsServer& server, bool is_stream) {
        portus::net_init();
        const auto addresses = portus::resolve_tcp(server.address, server.port);
        if (addresses.empty()) throw DnsError("DNS server address is invalid: " + server.address);
        const auto& address = addresses.front();
        const auto fd = ::socket(address.family, is_stream ? SOCK_STREAM : SOCK_DGRAM, 0);
        fd_ = static_cast<portus::socket_t>(fd);
        if (fd_ == portus::kInvalidSocket) throw DnsError("cannot open a DNS socket");
        portus::set_nonblocking(fd_);
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): ソケット API は sockaddr* で受け取る (§C2.5)
        (void)::connect(fd, reinterpret_cast<const sockaddr*>(address.data), static_cast<socklen_t>(address.len));
    }
    ~Socket() { portus::close_socket(fd_); }
    Socket(const Socket&) = delete;
    Socket& operator=(const Socket&) = delete;

    void send(std::string_view data, std::chrono::steady_clock::time_point deadline) const {
        while (!data.empty()) {
            wait(POLLOUT, deadline);
            const long sent = portus::socket_send(fd_, data.data(), data.size());
            if (sent > 0) data.remove_prefix(static_cast<std::size_t>(sent));
            else if (sent == 0 || !portus::last_error_would_block()) throw DnsError("DNS server is unreachable");
        }
    }
    std::string receive(std::size_t limit, std::chrono::steady_clock::time_point deadline) const {
        std::string buffer(limit, '\0');
        for (;;) {
            wait(POLLIN, deadline);
            const long size = portus::socket_recv(fd_, buffer.data(), buffer.size());
            if (size > 0) return buffer.substr(0, static_cast<std::size_t>(size));
            if (size == 0 || !portus::last_error_would_block()) throw DnsError("DNS server is unreachable");
        }
    }
    std::string receive_exactly(std::size_t size, std::chrono::steady_clock::time_point deadline) const {
        std::string out;
        while (out.size() < size) out += receive(size - out.size(), deadline);
        return out;
    }

private:
    void wait(short events, std::chrono::steady_clock::time_point deadline) const {
        const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now()).count();
        if (left <= 0 || poll_one(fd_, events, static_cast<int>(left)) <= 0) throw DnsError("DNS query timed out");
    }

    portus::socket_t fd_ = portus::kInvalidSocket;
};

DnsReply ask_tcp(const DnsServer& server, const std::string& query, DnsType type, std::chrono::steady_clock::time_point deadline) {
    const Socket socket(server, true);
    socket.send({std::string{static_cast<char>(query.size() >> 8), static_cast<char>(query.size() & 0xFF)} + query}, deadline);
    const std::string length = socket.receive_exactly(2, deadline);
    const std::size_t size = static_cast<std::size_t>(static_cast<std::uint8_t>(length[0])) << 8 | static_cast<std::uint8_t>(length[1]);
    return parse_dns_reply(socket.receive_exactly(size, deadline), query, type);
}

DnsReply ask(const DnsServer& server, const std::string& name, DnsType type, std::chrono::milliseconds timeout) {
    const std::string random = lapilli::crypto::random_bytes(2);
    const auto id = static_cast<std::uint16_t>(static_cast<std::uint8_t>(random[0]) << 8 | static_cast<std::uint8_t>(random[1]));
    const std::string query = encode_dns_query(id, name, type);
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    const Socket socket(server, false);
    socket.send(query, deadline);
    const auto reply = parse_dns_reply(socket.receive(kMaxReplyBytes, deadline), query, type);
    return reply.is_truncated ? ask_tcp(server, query, type, deadline) : reply;
}

} // namespace

std::string encode_dns_query(std::uint16_t id, std::string_view name, DnsType type) {
    std::string out;
    const auto word = [&](std::uint16_t value) {
        out.push_back(static_cast<char>(value >> 8));
        out.push_back(static_cast<char>(value & 0xFF));
    };
    for (const std::uint16_t value : {id, kRecursionDesired, std::uint16_t{1}, std::uint16_t{0}, std::uint16_t{0}, std::uint16_t{0}}) word(value);
    if (name.ends_with('.')) name.remove_suffix(1);
    for (const auto& label : lapilli::text::split(name, '.')) {
        if (label.empty() || label.size() > kMaxLabelBytes) throw DnsError("DNS name is invalid: " + std::string(name));
        out.push_back(static_cast<char>(label.size()));
        out += label;
    }
    out.push_back('\0');
    if (out.size() > kHeaderBytes + kMaxNameBytes) throw DnsError("DNS name is too long");
    word(static_cast<std::uint16_t>(type));
    word(kInternetClass);
    return out;
}

DnsReply parse_dns_reply(std::string_view reply, std::string_view query, DnsType type) {
    Reader reader(reply, 0);
    const bool is_same_id = reader.take(2) == query.substr(0, 2);
    const std::uint16_t flags = reader.word();
    const std::uint16_t questions = reader.word();
    const std::uint16_t answers = reader.word();
    reader.take(4);
    const std::string_view asked = query.substr(kHeaderBytes);
    const bool is_same_question = questions == 1 && lapilli::text::ascii_lower(reader.take(asked.size())) == lapilli::text::ascii_lower(asked);
    if (!is_same_id || !(flags & 0x8000) || !is_same_question) throw DnsError("DNS reply does not match the query");
    DnsReply out;
    out.is_truncated = flags & 0x0200;
    out.code = flags & 0x000F;
    if (out.is_truncated) return out;
    for (std::uint16_t i = 0; i < answers; ++i) {
        reader.name();
        const std::uint16_t record_type = reader.word();
        const std::uint16_t record_class = reader.word();
        reader.take(4);
        const std::size_t length = reader.word();
        const Reader data(reply, reader.position());
        reader.take(length);
        if (record_class == kInternetClass && record_type == static_cast<std::uint16_t>(type)) out.records.push_back(read_record(data, length, type));
    }
    return out;
}

std::vector<DnsRecord> query_dns(const std::vector<DnsServer>& servers, const std::string& name, DnsType type, const DnsOptions& options) {
    std::string failure = "no DNS servers";
    for (int round = 0; round < options.rounds; ++round) {
        for (const auto& server : servers) {
            DnsReply reply;
            try {
                reply = ask(server, name, type, options.timeout);
            } catch (const std::runtime_error& error) {
                failure = error.what();
                continue;
            }
            // 3 = 名前が無い。それ以外の失敗は次のサーバーへ。
            if (reply.code == 3) throw DnsError("DNS name was not found: " + name);
            if (reply.code != 0) {
                failure = "DNS server refused the query (" + std::to_string(reply.code) + ")";
                continue;
            }
            if (reply.records.empty()) throw DnsError("DNS name has no such records: " + name);
            return reply.records;
        }
    }
    throw DnsError(failure);
}

#ifdef _WIN32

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

#else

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

#endif

DnsQuery make_dns_query() {
    return [](const std::vector<std::string>& servers, const std::string& name, DnsType type) {
        std::vector<DnsServer> targets;
        for (const auto& address : servers.empty() ? system_dns_servers() : servers) targets.push_back({address, kDnsPort});
        return query_dns(targets, name, type);
    };
}

} // namespace ostiarius::net
