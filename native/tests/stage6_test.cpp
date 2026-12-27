// Domain: tls-acme-dns01
// 段6: LAN の URL・DNS の問い合わせ・証明書のうち、偽のサーバーとの比較 (scripts/native/acme-parity) では確かめにくいもの。
#include <random>
#include <string>
#include <vector>

#include "acme/cli.hpp"
#include "acme/keys.hpp"
#include "attestation/attestation.hpp"
#include "lan_dns/cloudflare.hpp"
#include "lapilli/test/check.hpp"
#include "net/dns_client.hpp"
#include "net/lan_route.hpp"

namespace {

using namespace std::chrono_literals;
namespace acme = ostiarius::acme;
namespace net = ostiarius::net;
using net::DnsType;

constexpr std::uint16_t kId = 0x1234;

std::string word(unsigned value) { return {static_cast<char>(value >> 8), static_cast<char>(value & 0xFF)}; }

/** query への応答。records は、名前から後ろをそのまま並べたもの。 */
std::string reply_to(const std::string& query, unsigned flags, unsigned count, const std::string& records) {
    return query.substr(0, 2) + word(flags) + word(1) + word(count) + word(0) + word(0) + query.substr(12) + records;
}

std::string record(const std::string& name, DnsType type, const std::string& data) {
    return name + word(static_cast<unsigned>(type)) + word(1) + std::string(4, '\0') + word(static_cast<unsigned>(data.size())) + data;
}

net::LanBaseUrlOptions lan_options(std::vector<net::InterfaceAddress> interfaces, std::string route = "", std::string hostname = "") {
    net::LanBaseUrlOptions out;
    out.port = 17590;
    out.hostname = std::move(hostname);
    out.sources = {[interfaces = std::move(interfaces)] { return interfaces; }, [route = std::move(route)] { return route; }};
    return out;
}

} // namespace

LAPILLI_TEST("the LAN URL is a private address or the certificate name") {
    const net::InterfaceAddress wired{"eth0", "10.0.0.5", true, false, 24};
    const net::InterfaceAddress wifi{"wlan0", "192.168.1.5", true, false, 24};
    const net::InterfaceAddress vpn{"tun0", "10.8.0.2", true, false, 24};
    const net::InterfaceAddress global{"eth1", "203.0.113.5", true, false, 24};
    LAPILLI_CHECK_EQ(net::detect_lan_base_url(lan_options({wired, wifi})).value_or(""), std::string("http://192.168.1.5:17590"));
    LAPILLI_CHECK_EQ(net::detect_lan_base_url(lan_options({wired, vpn}, "10.0.0.5")).value_or(""), std::string("http://10.0.0.5:17590"));
    LAPILLI_CHECK(!net::detect_lan_base_url(lan_options({wired, vpn}, "203.0.113.5")));
    LAPILLI_CHECK(!net::detect_lan_base_url(lan_options({global}, "203.0.113.5")));
    auto named = lan_options({}, "", "os.venue.test");
    named.protocol = "https";
    LAPILLI_CHECK_EQ(net::detect_lan_base_url(named).value_or(""), std::string("https://os.venue.test:17590"));
}

LAPILLI_TEST("DNS replies are read with compressed names and matched to the query") {
    const std::string query = net::encode_dns_query(kId, "Venue.test.", DnsType::ns);
    const std::string pointer = "\xC0\x0C";
    const auto reply = net::parse_dns_reply(
        reply_to(query, 0x8180, 3, record(pointer, DnsType::ns, "\x03ns1" + pointer) + record(pointer, DnsType::a, "\x0A\x01\x02\xFF") +
                                       record(pointer, DnsType::ns, std::string("\x03ns2\x05other\x00", 11))),
        query, DnsType::ns);
    LAPILLI_CHECK_EQ(reply.records.size(), std::size_t{2});
    LAPILLI_CHECK_EQ(reply.records[0].front(), std::string("ns1.Venue.test"));
    LAPILLI_CHECK_EQ(reply.records[1].front(), std::string("ns2.other"));
    const auto address = net::parse_dns_reply(reply_to(query, 0x8180, 1, record(pointer, DnsType::a, "\x0A\x01\x02\xFF")), query, DnsType::a);
    LAPILLI_CHECK_EQ(address.records[0].front(), std::string("10.1.2.255"));
    LAPILLI_CHECK_EQ(net::parse_dns_reply(reply_to(query, 0x8183, 0, ""), query, DnsType::ns).code, 3);
    LAPILLI_CHECK(net::parse_dns_reply(reply_to(query, 0x8380, 0, ""), query, DnsType::ns).is_truncated);

    const std::string other_id = net::encode_dns_query(kId + 1, "venue.test", DnsType::ns);
    const std::string other_name = net::encode_dns_query(kId, "other.test", DnsType::ns);
    LAPILLI_CHECK_THROWS_AS(net::parse_dns_reply(reply_to(other_id, 0x8180, 0, ""), query, DnsType::ns), net::DnsError);
    LAPILLI_CHECK_THROWS_AS(net::parse_dns_reply(reply_to(other_name, 0x8180, 0, ""), query, DnsType::ns), net::DnsError);
    LAPILLI_CHECK_THROWS_AS(net::parse_dns_reply(query, query, DnsType::ns), net::DnsError);
}

LAPILLI_TEST("broken DNS replies are refused without reading past the end") {
    const std::string query = net::encode_dns_query(kId, "venue.test", DnsType::txt);
    const std::string pointer = "\xC0\x0C";
    const std::string loop = "\xC0" + std::string(1, static_cast<char>(query.size()));
    for (const std::string& records : {std::string("\xC0"), loop + std::string(10, '\0'), record(pointer, DnsType::txt, "\x05" "abc"),
                                       record(pointer, DnsType::txt, "\x03" "abc").substr(0, 14), std::string(200, '\x3F')}) {
        LAPILLI_CHECK_THROWS_AS(net::parse_dns_reply(reply_to(query, 0x8180, 1, records), query, DnsType::txt), net::DnsError);
    }
    const std::string valid = reply_to(query, 0x8180, 2, record(pointer, DnsType::txt, "\x03" "abc\x01" "d") + record(pointer, DnsType::cname, "\x01x" + pointer));
    std::mt19937 random(20261224);
    for (int i = 0; i < 20'000; ++i) {
        std::string broken = valid;
        for (unsigned changes = random() % 4; changes > 0; --changes) broken[random() % broken.size()] = static_cast<char>(random());
        broken.resize(random() % (broken.size() + 1));
        for (const auto type : {DnsType::txt, DnsType::cname, DnsType::a}) {
            try {
                net::parse_dns_reply(broken, query, type);
            } catch (const net::DnsError&) {
            }
        }
    }
}

LAPILLI_TEST("DNS names that cannot be asked are refused, and a silent server times out") {
    LAPILLI_CHECK_THROWS_AS(net::encode_dns_query(kId, "a..b", DnsType::a), net::DnsError);
    LAPILLI_CHECK_THROWS_AS(net::encode_dns_query(kId, "", DnsType::a), net::DnsError);
    LAPILLI_CHECK_THROWS_AS(net::encode_dns_query(kId, std::string(64, 'a') + ".test", DnsType::a), net::DnsError);
    std::string long_name = "a";
    while (long_name.size() < 260) long_name += ".a";
    LAPILLI_CHECK_THROWS_AS(net::encode_dns_query(kId, long_name, DnsType::a), net::DnsError);
    LAPILLI_CHECK_THROWS_AS(net::query_dns({}, "venue.test", DnsType::a), net::DnsError);
    LAPILLI_CHECK_THROWS_AS(net::query_dns({{"127.0.0.1", 9}}, "venue.test", DnsType::a, {50ms, 2}), net::DnsError);
    LAPILLI_CHECK_THROWS_AS(net::query_dns({{"not an address", 53}}, "venue.test", DnsType::a, {50ms, 1}), net::DnsError);
    LAPILLI_CHECK(!net::system_dns_servers().empty());
}

LAPILLI_TEST("only RSA and the three curves are accepted as account keys") {
    const auto key = acme::PrivateKey::generate_rsa();
    LAPILLI_CHECK_EQ(acme::PrivateKey::from_pem(key.pem()).jwk(), key.jwk());
    LAPILLI_CHECK_EQ(key.sign("data"), key.sign("data"));
    LAPILLI_CHECK_THROWS_AS(acme::PrivateKey::from_pem("broken"), acme::KeyError);
    LAPILLI_CHECK_THROWS_AS(acme::PrivateKey::from_pem(ostiarius::attestation::GatewayKey::generate().private_key_pem()), acme::KeyError);
    LAPILLI_CHECK_THROWS_AS(key.certificate_request(std::string(65, 'a')), acme::KeyError);
}

LAPILLI_TEST("an incomplete LAN DNS setting stops the start before anything is sent") {
    bool is_sent = false;
    const ostiarius::server::Fetch fetch = [&](const std::string&, const portus::FetchRequest&) {
        is_sent = true;
        return portus::FetchResponse();
    };
    const auto start = [&](std::map<std::string, std::string, std::less<>> env) {
        return ostiarius::lan_dns::update_at_startup(ostiarius::config::env_from_map(std::move(env)), fetch, {});
    };
    LAPILLI_CHECK_EQ(start({}), std::string("off"));
    LAPILLI_CHECK_THROWS_AS(start({{"OSTIARIUS_LAN_DNS_MODE", "cloudflare"}}), ostiarius::lan_dns::LanDnsError);
    LAPILLI_CHECK(!is_sent);
}
