// Domain: lan-dns-publication
#pragma once
// 指定した DNS サーバーへ直接たずねる小さなクライアント (RFC 1035)。Node 版の node:dns の Resolver の代わりで、
// ACME の DNS-01 で権威サーバーに TXT が行き渡ったかを確かめるのに使う。UDP で聞き、切り詰められた答えは TCP で聞き直す。

#include <chrono>
#include <cstdint>
#include <functional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace ostiarius::net {

enum class DnsType : std::uint16_t { a = 1, ns = 2, cname = 5, soa = 6, txt = 16 };

/** 答えが無い (名前が無い・その型のレコードが無い・サーバーの拒否・時間切れ)。 */
class DnsError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

struct DnsServer {
    /** IPv4 か IPv6 の数値表記。 */
    std::string address;
    int port = 53;
};

struct DnsOptions {
    std::chrono::milliseconds timeout{3'000};
    /** 全部のサーバーを何巡するか。 */
    int rounds = 3;
};

/** レコード 1 つの中身。TXT は区切りごと、それ以外は 1 つ (A はアドレス、NS・CNAME・SOA は名前)。 */
using DnsRecord = std::vector<std::string>;

/** その型のレコードを全部返す (空では返さない)。servers が空なら OS に設定されたサーバー。 */
using DnsQuery = std::function<std::vector<DnsRecord>(const std::vector<std::string>& servers, const std::string& name, DnsType type)>;

std::vector<DnsRecord> query_dns(const std::vector<DnsServer>& servers, const std::string& name, DnsType type, const DnsOptions& options = {});
/** OS に設定された DNS サーバー。 */
std::vector<std::string> system_dns_servers();
/** port 53 に聞く本物の実装。 */
DnsQuery make_dns_query();

/** 応答のうち、id と質問が合うものだけを読む。合わなければ・壊れていれば DnsError。 */
struct DnsReply {
    bool is_truncated = false;
    int code = 0;
    std::vector<DnsRecord> records;
};
std::string encode_dns_query(std::uint16_t id, std::string_view name, DnsType type);
DnsReply parse_dns_reply(std::string_view reply, std::string_view query, DnsType type);

} // namespace ostiarius::net
