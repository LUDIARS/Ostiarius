// Domain: tls-acme-dns01
#include "acme/cloudflare_txt.hpp"

#include <vector>

#include "lapilli/text.hpp"
#include "lapilli/url.hpp"
#include "server/message.hpp"

namespace ostiarius::acme {

using lapilli::Json;
using lapilli::url::encode_uri_component;

namespace {

constexpr const char* kApi = "https://api.cloudflare.com/client/v4";
constexpr int kRecordTtlSeconds = 120;
constexpr std::int64_t kPropagationTimeoutMs = 120'000;
constexpr std::int64_t kPropagationIntervalMs = 2'000;
constexpr std::string_view kChallengePrefix = "_acme-challenge.";

/** 末尾の `.` を落とす。 */
std::string plain_hostname(std::string_view hostname) {
    std::string out = lapilli::text::js_trim(hostname);
    if (out.ends_with('.')) out.pop_back();
    return out;
}

/** 失敗の理由。JSON でない応答や errors の無い応答でも、HTTP の状態だけは残す。 */
std::string failure_detail(const std::optional<Json>& body) {
    const auto* errors = server::field(body, "errors");
    if (!errors || !errors->is_array()) return "unparsable response body";
    std::string out;
    for (const auto& error : *errors) {
        if (!out.empty()) out += ", ";
        out += server::string_field(error, "message").value_or("unknown error");
    }
    return out;
}

} // namespace

std::string derive_zone_name(std::string_view hostname) {
    std::vector<std::string> labels;
    for (auto& label : lapilli::text::split(plain_hostname(hostname), '.')) {
        if (!label.empty()) labels.push_back(std::move(label));
    }
    if (labels.size() < 2) throw CloudflareError("OSTIARIUS_LAN_HOSTNAME must be a fully-qualified hostname: " + std::string(hostname));
    return labels[labels.size() - 2] + "." + labels.back();
}

std::string challenge_record_name(std::string_view hostname) { return std::string(kChallengePrefix) + plain_hostname(hostname); }

TxtRecord CloudflareTxt::create(const std::string& hostname, const std::string& value) const {
    const std::string zone_name = derive_zone_name(hostname);
    const Json zones = call("/zones?name=" + encode_uri_component(zone_name));
    std::string zone_id;
    for (const auto& zone : zones.is_array() ? zones : Json::array()) {
        if (zone_id.empty() && server::string_field(zone, "name") == zone_name) zone_id = server::string_field(zone, "id").value_or("");
    }
    if (zone_id.empty()) throw CloudflareError("Cloudflare zone was not found: " + zone_name);
    const std::string name = challenge_record_name(hostname);
    const Json record = call("/zones/" + encode_uri_component(zone_id) + "/dns_records", "POST",
                             lapilli::json::stringify(Json{{"type", "TXT"}, {"name", name}, {"content", value}, {"ttl", kRecordTtlSeconds}}));
    const auto id = server::string_field(record, "id");
    if (!id || id->empty()) throw CloudflareError("Cloudflare DNS response has no record id");
    return {*id, name, zone_id};
}

void CloudflareTxt::remove(const TxtRecord& record) const {
    call("/zones/" + encode_uri_component(record.zone_id) + "/dns_records/" + encode_uri_component(record.id), "DELETE");
}

void CloudflareTxt::wait_for_propagation(const std::string& record_name, const std::string& expected) const {
    const std::string hostname = record_name.starts_with(kChallengePrefix) ? record_name.substr(kChallengePrefix.size()) : record_name;
    const std::string zone_name = derive_zone_name(hostname);
    std::vector<std::string> servers;
    for (const auto& nameserver : io_.dns({}, zone_name, net::DnsType::ns)) {
        try {
            for (const auto& address : io_.dns({}, nameserver.front(), net::DnsType::a)) servers.push_back(address.front());
        } catch (const net::DnsError&) {
            // 権威が 1 つでも引ければ確かめられる。
        }
    }
    if (servers.empty()) throw CloudflareError("No authoritative DNS addresses found for " + zone_name);

    const std::int64_t deadline = io_.now() + kPropagationTimeoutMs;
    while (io_.now() < deadline) {
        try {
            for (const auto& parts : io_.dns(servers, record_name, net::DnsType::txt)) {
                std::string value;
                for (const auto& part : parts) value += part;
                if (value == expected) return;
            }
        } catch (const net::DnsError&) {
            // 行き渡るまでは「名前が無い」と答えることがある。
        }
        io_.sleep(kPropagationIntervalMs);
    }
    throw CloudflareError("DNS-01 TXT record did not propagate within " + std::to_string(kPropagationTimeoutMs) + "ms");
}

Json CloudflareTxt::call(const std::string& path, const std::string& method, const std::string& body) const {
    portus::FetchRequest request;
    request.method = method;
    request.headers = {{"Authorization", "Bearer " + api_token_}, {"Content-Type", "application/json"}};
    request.body = body;
    const auto response = io_.fetch(kApi + path, request);
    const auto reply = lapilli::json::try_parse(response.body);
    const auto* success = server::field(reply, "success");
    if (!response.ok() || !success || *success != Json(true)) {
        throw CloudflareError("Cloudflare DNS request failed (" + std::to_string(response.status) + "): " + failure_detail(reply));
    }
    const auto* result = server::field(reply, "result");
    return result ? *result : Json(nullptr);
}

} // namespace ostiarius::acme
