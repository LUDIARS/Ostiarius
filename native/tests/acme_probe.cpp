// Domain: tls-acme-dns01
// scripts/native/acme-parity が動かす C++ 版の側。ACME の CLI と LAN DNS の更新を、偽のサーバーに向けて動かす。
// 差し替えるのは Cloudflare の URL・DNS の port・待ち時間・インタフェースだけ (node-side.ts と同じ)。結果を JSON 1 行で出す。
#include <charconv>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include "acme/cli.hpp"
#include "lan_dns/cloudflare.hpp"
#include "lapilli/json.hpp"

namespace {

using lapilli::Json;
namespace net = ostiarius::net;

constexpr std::string_view kCloudflare = "https://api.cloudflare.com";

std::vector<net::InterfaceAddress> read_interfaces(const std::string& text) {
    std::vector<net::InterfaceAddress> out;
    const Json table = lapilli::json::parse(text);
    for (const auto& [name, addresses] : table.items()) {
        for (const auto& item : addresses) {
            out.push_back({name, item.at("address").get<std::string>(), item.at("family") == "IPv4", item.at("internal").get<bool>(), 24});
        }
    }
    return out;
}

int port_of(std::string_view text) {
    int port = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), port);
    if (error != std::errc() || end != text.data() + text.size()) throw std::invalid_argument("PROBE_DNS_PORT must be a number");
    return port;
}

} // namespace

int main(int argc, char** argv) {
    const auto args = ostiarius::config::process_args(argc, argv);
    const auto env = ostiarius::config::process_env();
    const std::string base = env("PROBE_BASE").value_or("");
    const int dns_port = port_of(env("PROBE_DNS_PORT").value_or("0"));
    Json waits = Json::array();
    std::int64_t skipped = 0;

    ostiarius::acme::Io io;
    io.fetch = [&](std::string url, const portus::FetchRequest& request) {
        if (url.starts_with(kCloudflare)) url.replace(0, kCloudflare.size(), base);
        return portus::fetch(url, request);
    };
    io.dns = [&](const std::vector<std::string>& servers, const std::string& name, net::DnsType type) {
        std::vector<net::DnsServer> targets;
        for (const auto& address : servers.empty() ? std::vector<std::string>{"127.0.0.1"} : servers) targets.push_back({address, dns_port});
        return net::query_dns(targets, name, type);
    };
    io.sleep = [&](std::int64_t ms) {
        waits.push_back(ms);
        skipped += ms;
    };
    io.now = [&] { return ostiarius::http_security::system_now_ms() + skipped; };
    io.warn = [](const std::string& line) { std::cerr << line << "\n"; };

    Json out;
    try {
        if (args.at(0) == "tls") {
            out["result"] = ostiarius::acme::run_cli({args.begin() + 1, args.end()}, env, io);
        } else {
            out["result"] = ostiarius::lan_dns::update_at_startup(env, io.fetch, read_interfaces(env("PROBE_INTERFACES").value_or("{}")));
        }
    } catch (const std::exception& error) {
        out["error"] = error.what();
    }
    out["waits"] = std::move(waits);
    std::cout << lapilli::json::stringify(out) << "\n";
    return 0;
}
