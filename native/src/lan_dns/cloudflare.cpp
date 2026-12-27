// Domain: lan-dns-publication
#include "lan_dns/cloudflare.hpp"

#include <vector>

#include "lapilli/json.hpp"
#include "lapilli/url.hpp"
#include "server/message.hpp"

namespace ostiarius::lan_dns {

using lapilli::Json;
using lapilli::url::encode_uri_component;

namespace {

constexpr const char* kApi = "https://api.cloudflare.com/client/v4";
constexpr int kTimeoutMs = 10'000;
constexpr int kRecordTtlSeconds = 120;

struct Record {
    std::string id;
    std::string name;
    std::string type;
    std::string content;
    bool is_dns_only = false;
};

Record read_record(const Json& value) {
    const auto text = [&](const char* key) { return server::string_field(value, key).value_or(""); };
    const auto* proxied = server::field(value, "proxied");
    return {text("id"), text("name"), text("type"), text("content"), proxied && *proxied == Json(false)};
}

class Api {
public:
    Api(const std::string& token, const server::Fetch& fetch) : token_(token), fetch_(fetch) {}

    /** result が無い・success でない応答は LanDnsError。 */
    Json call(const std::string& path, const std::string& method = "GET", const Json* payload = nullptr) const {
        portus::FetchRequest request;
        request.method = method;
        request.timeout_ms = kTimeoutMs;
        request.headers = {{"Authorization", "Bearer " + token_}, {"Content-Type", "application/json"}};
        if (payload) request.body = lapilli::json::stringify(*payload);
        portus::FetchResponse response;
        try {
            response = fetch_(kApi + path, request);
        } catch (const std::exception&) {
            throw LanDnsError("LAN DNS request failed; outcome may be unknown; no automatic retry");
        }
        auto body = lapilli::json::try_parse(response.body);
        const auto* success = server::field(body, "success");
        const auto* result = server::field(body, "result");
        if (!response.ok() || !success || *success != Json(true) || !result || result->is_null()) {
            throw LanDnsError("LAN DNS request failed (HTTP " + std::to_string(response.status) + "); no automatic retry");
        }
        return *std::move(body);
    }

private:
    const std::string& token_;
    const server::Fetch& fetch_;
};

/** ホスト名が持つアドレス系のレコード。無ければ nullopt、管理できない形なら LanDnsError。 */
std::optional<Record> find_record(const Api& api, const std::string& records_path, const std::string& hostname) {
    const Json list = api.call(records_path + "?name=" + encode_uri_component(hostname) + "&per_page=100");
    const Json& items = list.at("result");
    const auto* info = server::field(list, "result_info");
    const auto* pages = info ? server::field(*info, "total_pages") : nullptr;
    if (!items.is_array() || (pages && pages->is_number() && lapilli::json::js_number_value(*pages) > 1)) {
        throw LanDnsError("LAN DNS record list is incomplete");
    }
    std::vector<Record> records;
    for (const auto& item : items) {
        auto record = read_record(item);
        if (record.name == hostname && (record.type == "A" || record.type == "AAAA" || record.type == "CNAME")) records.push_back(std::move(record));
    }
    if (records.empty()) return std::nullopt;
    const Record& current = records.front();
    if (records.size() > 1 || current.type != "A" || !current.is_dns_only || !net::is_rfc1918_ipv4(current.content) || current.id.empty()) {
        throw LanDnsError("LAN DNS conflicts with existing records; no changes made");
    }
    return current;
}

} // namespace

std::string sync_record(const Config& config, const std::string& address, const server::Fetch& fetch) {
    if (!net::is_rfc1918_ipv4(address)) throw LanDnsError("LAN DNS requires a private IPv4 address");
    const Api api(config.api_token, fetch);
    const std::string base = "/zones/" + encode_uri_component(config.zone_id);
    const auto zone = api.call(base);
    const auto zone_name = server::string_field(zone.at("result"), "name");
    if (!zone_name || !config.hostname.ends_with("." + *zone_name)) {
        throw LanDnsError("LAN DNS hostname must be a subdomain of the configured zone");
    }
    const std::string records_path = base + "/dns_records";
    const auto current = find_record(api, records_path, config.hostname);
    if (current && current->content == address) return "unchanged";

    const Json payload = current ? Json{{"content", address}}
                                 : Json{{"type", "A"}, {"name", config.hostname}, {"content", address}, {"ttl", kRecordTtlSeconds}, {"proxied", false}};
    const Json written = current ? api.call(records_path + "/" + encode_uri_component(current->id), "PATCH", &payload) : api.call(records_path, "POST", &payload);
    const std::string id = read_record(written.at("result")).id;
    if (id.empty()) throw LanDnsError("LAN DNS write outcome is unknown; missing record ID");
    const auto verified = read_record(api.call(records_path + "/" + encode_uri_component(id)).at("result"));
    if (verified.name != config.hostname || verified.type != "A" || verified.content != address || !verified.is_dns_only) {
        throw LanDnsError("LAN DNS read-back mismatch; no automatic retry");
    }
    return current ? "updated" : "created";
}

std::string update_at_startup(const config::Env& env, const server::Fetch& fetch, const std::vector<net::InterfaceAddress>& interfaces) {
    const auto config = load_config(env);
    return config ? sync_record(*config, select_address(config->interface_name, interfaces), fetch) : "off";
}

} // namespace ostiarius::lan_dns
