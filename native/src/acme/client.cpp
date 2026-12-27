// Domain: tls-acme-dns01
#include "acme/client.hpp"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <string_view>

#include "lapilli/crypto.hpp"
#include "lapilli/text.hpp"
#include "server/message.hpp"

namespace ostiarius::acme {

using lapilli::Json;
using lapilli::crypto::base64url_encode;

namespace {

constexpr const char* kBadNonce = "urn:ietf:params:acme:error:badNonce";
constexpr const char* kUserAgent = "ostiarius-native";
constexpr int kMaxNonceRetries = 5;
constexpr int kMaxHttpRetries = 5;
constexpr std::int64_t kHttpRetrySeconds = 5;
constexpr int kMaxAttempts = 10;
constexpr std::int64_t kFirstBackoffMs = 5'000;
constexpr std::int64_t kMaxBackoffMs = 30'000;
constexpr int kMaxCnameSteps = 10;

/** 待っても変わらない失敗 (retry をやめる)。 */
class Settled : public AcmeError {
public:
    using AcmeError::AcmeError;
};

/** at から始まる数字の並び。無ければ nullopt。長すぎる分は読まない。 */
std::optional<std::int64_t> digits_at(std::string_view text, std::size_t at, std::size_t max_digits) {
    if (at >= text.size()) return std::nullopt;
    std::int64_t value = 0;
    const char* first = text.data() + at;
    const auto result = std::from_chars(first, first + std::min(max_digits, text.size() - at), value);
    return result.ec == std::errc() && value >= 0 ? std::optional(value) : std::nullopt;
}

/** HTTP の日付 (`Wed, 21 Oct 2026 07:28:00 GMT`) を epoch 秒にする。 */
std::optional<std::int64_t> parse_http_date(std::string_view text) {
    static constexpr std::string_view kMonths = "JanFebMarAprMayJunJulAugSepOctNovDec";
    const auto month = text.size() < 29 ? std::string_view::npos : kMonths.find(text.substr(8, 3));
    const auto day = digits_at(text, 5, 2);
    const auto year = digits_at(text, 12, 4);
    const auto hour = digits_at(text, 17, 2);
    const auto minute = digits_at(text, 20, 2);
    const auto second = digits_at(text, 23, 2);
    if (month == std::string_view::npos || month % 3 != 0 || !day || !year || !hour || !minute || !second) return std::nullopt;
    const std::chrono::year_month_day date{std::chrono::year(static_cast<int>(*year)), std::chrono::month(static_cast<unsigned>(month / 3 + 1)),
                                           std::chrono::day(static_cast<unsigned>(*day))};
    const auto days = std::chrono::sys_days(date).time_since_epoch().count();
    return days * std::int64_t{86'400} + *hour * 3600 + *minute * 60 + *second;
}

/** Retry-After の秒数。無い・過去・読めないなら 0。 */
std::int64_t retry_after_seconds(const std::string& header, std::int64_t now_ms) {
    constexpr std::size_t kMaxDigits = 9;
    if (const auto seconds = digits_at(header, 0, kMaxDigits)) return *seconds;
    const auto at = parse_http_date(header);
    return at ? std::max<std::int64_t>((*at * 1000 - now_ms + 999) / 1000, 0) : 0;
}

/** 相手の本文から、運用者に見せる 1 行を作る。 */
std::string describe(const std::optional<Json>& json, const std::string& text) {
    const auto text_or_json = [](const Json& value) { return value.is_string() ? value.get<std::string>() : lapilli::json::stringify(value); };
    std::string out;
    if (json) {
        const auto* error = server::field(json, "error");
        const auto* detail = error ? server::field(*error, "detail") : server::field(json, "detail");
        out = detail ? text_or_json(*detail) : error ? text_or_json(*error) : lapilli::json::stringify(*json);
    } else if (!text.empty()) {
        out = lapilli::json::stringify(Json(text));
    }
    std::erase(out, '\n');
    return out;
}

Order read_order(const Json& json, std::string url) {
    const auto text = [&](const char* key) { return server::string_field(json, key).value_or(""); };
    Order out{std::move(url), text("finalize"), text("status"), text("certificate"), {}};
    if (const auto* items = server::field(json, "authorizations"); items && items->is_array()) {
        for (const auto& item : *items) {
            if (item.is_string()) out.authorizations.push_back(item.get<std::string>());
        }
    }
    return out;
}

/** CNAME をたどって TXT を集める。見つからなければ AcmeError。 */
std::vector<std::string> walk_txt(const net::DnsQuery& dns, const std::vector<std::string>& servers, std::string name) {
    for (int step = 0; step < kMaxCnameSteps; ++step) {
        try {
            name = dns(servers, name, net::DnsType::cname).front().front();
        } catch (const net::DnsError&) {
            break;
        }
    }
    try {
        std::vector<std::string> values;
        for (const auto& record : dns(servers, name, net::DnsType::txt)) values.insert(values.end(), record.begin(), record.end());
        return values;
    } catch (const net::DnsError&) {
        throw AcmeError("No TXT records found for name: " + name);
    }
}

/** 名前を受け持つ権威サーバー。たどれなければ空 (既定のサーバーに聞く)。 */
std::vector<std::string> authoritative_servers(const net::DnsQuery& dns, std::string name) {
    for (;;) {
        try {
            dns({}, name, net::DnsType::soa);
            break;
        } catch (const net::DnsError&) {
            const auto dot = name.find('.');
            name = dot == std::string::npos ? std::string() : name.substr(dot + 1);
            if (name.find('.') == std::string::npos) return {};
        }
    }
    try {
        std::vector<std::string> out;
        for (const auto& server : dns({}, name, net::DnsType::ns)) {
            for (const auto& address : dns({}, server.front(), net::DnsType::a)) out.push_back(address.front());
        }
        return out;
    } catch (const net::DnsError&) {
        return {};
    }
}

} // namespace

Client::Reply Client::request(const std::string& url, const std::string& method, const std::string& body) {
    portus::FetchRequest sent;
    sent.method = method;
    sent.headers = {{"Accept", "application/json, text/plain, */*"}, {"Content-Type", "application/jose+json"}, {"User-Agent", kUserAgent}};
    sent.body = body;
    // 429・5xx・通信の失敗は、同じ要求を間を空けて送り直す (RFC 8555 §6.6)。
    for (int attempt = 1;; ++attempt) {
        std::optional<portus::FetchResponse> response;
        std::string failure;
        try {
            response = io_.fetch(url, sent);
        } catch (const std::exception& error) {
            failure = error.what();
        }
        const bool is_retryable = !response || response->status == 429 || response->status >= 500;
        if (!is_retryable || attempt > kMaxHttpRetries) {
            if (!response) throw AcmeError(failure);
            return {response->status, response->headers, response->body, lapilli::json::try_parse(response->body)};
        }
        const auto seconds = response ? retry_after_seconds(response->headers.get("retry-after"), io_.now()) : 0;
        io_.sleep((seconds > 0 ? seconds : kHttpRetrySeconds * attempt) * 1000);
    }
}

std::string Client::resource(const std::string& name) {
    if (!directory_) {
        auto reply = request(directory_url_, "GET");
        if (reply.status >= 400) {
            throw AcmeError("Attempting to read ACME directory returned error " + std::to_string(reply.status) + ": " + directory_url_);
        }
        if (reply.text.empty()) throw AcmeError("Attempting to read ACME directory returned no data");
        directory_ = reply.json ? std::move(*reply.json) : Json(reply.text);
    }
    const auto url = server::string_field(*directory_, name);
    if (!url || url->empty()) throw AcmeError("Unable to locate API resource URL in ACME directory: \"" + name + "\"");
    return *url;
}

std::string Client::new_nonce() {
    const auto nonce = request(resource("newNonce"), "HEAD").headers.get("replay-nonce");
    if (nonce.empty()) throw AcmeError("Failed to get nonce from ACME provider");
    return nonce;
}

std::string Client::signed_body(const std::string& url, const std::optional<Json>& payload, const std::string& nonce, bool uses_account) const {
    Json header = {{"alg", key_.algorithm()}, {"url", url}, {"nonce", nonce}};
    if (uses_account) header["kid"] = account_url_;
    else header["jwk"] = key_.jwk();
    const std::string body = payload ? base64url_encode(lapilli::json::stringify(*payload)) : std::string();
    const std::string head = base64url_encode(lapilli::json::stringify(header));
    return lapilli::json::stringify(Json{{"payload", body}, {"protected", head}, {"signature", base64url_encode(key_.sign(head + "." + body))}});
}

Client::Reply Client::post(const std::string& url, const std::optional<Json>& payload, const std::vector<int>& allowed, bool uses_account) {
    if (uses_account && account_url_.empty()) throw AcmeError("No account URL found, register account first");
    std::string nonce;
    for (int retries = 0;; ++retries) {
        if (nonce.empty()) nonce = new_nonce();
        auto reply = request(url, "POST", signed_body(url, payload, nonce, uses_account));
        if (reply.status == 400 && retries < kMaxNonceRetries && server::string_field(reply.json, "type") == kBadNonce) {
            nonce = reply.headers.get("replay-nonce");
            continue;
        }
        if (std::find(allowed.begin(), allowed.end(), reply.status) == allowed.end()) throw AcmeError(describe(reply.json, reply.text));
        return reply;
    }
}

void Client::create_account(const std::string& email) {
    const Json data = {{"termsOfServiceAgreed", true}, {"contact", Json::array({"mailto:" + email})}};
    const auto reply = post(resource("newAccount"), data, {200, 201}, false);
    account_url_ = reply.headers.get("location");
    // 200 は、同じ鍵のアカウントが既にある。
    if (reply.status == 200) post(account_url_, data, {200, 202});
}

Order Client::create_order(const std::string& hostname) {
    const auto reply = post(resource("newOrder"), Json{{"identifiers", Json::array({Json{{"type", "dns"}, {"value", hostname}}})}}, {201});
    const auto url = reply.headers.get("location");
    if (url.empty()) throw AcmeError("Creating a new order did not return an order link");
    return read_order(reply.json.value_or(Json(nullptr)), url);
}

std::vector<Authorization> Client::authorizations(const Order& order) {
    std::vector<Authorization> out;
    for (const auto& url : order.authorizations) {
        const auto reply = post(url, std::nullopt, {200});
        const auto* identifier = server::field(reply.json, "identifier");
        const auto* challenges = server::field(reply.json, "challenges");
        Authorization item{identifier ? server::string_field(*identifier, "value").value_or("") : "", std::nullopt};
        if (challenges && challenges->is_array()) {
            for (const auto& challenge : *challenges) {
                if (item.dns_challenge || server::string_field(challenge, "type") != "dns-01") continue;
                item.dns_challenge = Challenge{server::string_field(challenge, "url").value_or(""), server::string_field(challenge, "token").value_or("")};
            }
        }
        out.push_back(std::move(item));
    }
    return out;
}

std::string Client::dns_value(const Challenge& challenge) const {
    const auto thumbprint = base64url_encode(lapilli::crypto::sha256_raw(lapilli::json::stringify(key_.jwk())));
    return base64url_encode(lapilli::crypto::sha256_raw(challenge.token + "." + thumbprint));
}

void Client::verify_dns(const Authorization& authorization, const std::string& expected) {
    const std::string name = "_acme-challenge." + authorization.identifier;
    retry([&] {
        std::vector<std::string> values;
        try {
            values = walk_txt(io_.dns, {}, name);
        } catch (const AcmeError&) {
            values = walk_txt(io_.dns, authoritative_servers(io_.dns, name), name);
        }
        if (std::find(values.begin(), values.end(), expected) == values.end()) throw AcmeError("Authorization not found in DNS TXT record: " + name);
    });
}

void Client::complete(const Challenge& challenge) { post(challenge.url, Json::object(), {200}); }

Json Client::wait_for_status(const std::string& url) {
    Json out;
    retry([&] {
        auto reply = post(url, std::nullopt, {200});
        const auto status = server::string_field(reply.json, "status").value_or("undefined");
        if (status == "invalid") throw Settled(describe(reply.json, reply.text));
        if (status == "pending" || status == "processing") throw AcmeError("Operation is pending or processing");
        if (status != "ready" && status != "valid") throw AcmeError("Unexpected item status: " + status);
        out = *std::move(reply.json);
    });
    return out;
}

void Client::retry(const std::function<void()>& attempt) {
    std::int64_t wait_ms = kFirstBackoffMs;
    for (int count = 1;; ++count) {
        try {
            return attempt();
        } catch (const Settled&) {
            throw;
        } catch (const std::exception&) {
            if (count >= kMaxAttempts) throw;
        }
        io_.sleep(wait_ms);
        wait_ms = std::min(wait_ms * 2, kMaxBackoffMs);
    }
}

Order Client::finalize(const Order& order, const std::string& csr_der) {
    if (order.finalize.empty()) throw AcmeError("Unable to finalize order, URL not found");
    const auto reply = post(order.finalize, Json{{"csr", base64url_encode(csr_der)}}, {200});
    return read_order(reply.json.value_or(Json(nullptr)), order.url);
}

std::string Client::certificate(Order order) {
    if (order.status != "ready" && order.status != "valid") order = read_order(wait_for_status(order.url), order.url);
    if (order.certificate.empty()) throw AcmeError("Unable to download certificate, URL not found");
    return post(order.certificate, std::nullopt, {200}).text;
}

} // namespace ostiarius::acme
