// Domain: lan-http-security
// 段1の物差し: HTTP の防御判定 (http-security/*) が Node 版と同じ答えを出すこと。
// fixture は scripts/native/make-fixtures.ts が Node 版の関数から作る。
#include <optional>
#include <string>

#include "http_security/host_allowlist.hpp"
#include "http_security/lan_routes.hpp"
#include "http_security/loopback.hpp"
#include "http_security/nonce.hpp"
#include "http_security/origin_allowlist.hpp"
#include "http_security/rate_limit.hpp"
#include "http_security/security_headers.hpp"
#include "http_security/transport.hpp"
#include "lapilli/crypto.hpp"
#include "lapilli/fs.hpp"
#include "lapilli/json.hpp"
#include "lapilli/test/check.hpp"

namespace hs = ostiarius::http_security;

namespace {

const lapilli::Json& fixture() {
    static const lapilli::Json value =
        lapilli::json::parse(lapilli::fs::read_file_or_throw(OSTIARIUS_NATIVE_FIXTURES "/http_security.json", 4 << 20));
    return value;
}

std::optional<std::string> optional_string(const lapilli::Json& value) {
    if (value.is_null()) return std::nullopt;
    return value.get<std::string>();
}

// Node は Host ヘッダを latin1 で読む。fixture の文字列 (UTF-8) を latin1 のバイト列に戻す。
std::string to_latin1(const std::string& utf8) {
    std::string out;
    for (std::size_t i = 0; i < utf8.size(); ++i) {
        const auto c = static_cast<unsigned char>(utf8[i]);
        if (c < 0x80) {
            out.push_back(static_cast<char>(c));
        } else {
            const auto next = static_cast<unsigned char>(utf8[++i]);
            out.push_back(static_cast<char>(((c & 0x1F) << 6) | (next & 0x3F)));
        }
    }
    return out;
}

} // namespace

LAPILLI_TEST("is_loopback_address matches isLoopbackAddress") {
    for (const auto& c : fixture().at("loopback")) {
        const auto input = optional_string(c.at("input"));
        const auto address = input ? std::optional<std::string_view>(*input) : std::nullopt;
        if (hs::is_loopback_address(address) != c.at("output").get<bool>()) std::fprintf(stderr, "  input %s\n", c.at("input").dump().c_str());
        LAPILLI_CHECK_EQ(hs::is_loopback_address(address), c.at("output").get<bool>());
    }
}

LAPILLI_TEST("is_allowed_host matches isAllowedHost") {
    const auto& a = fixture().at("hostAllowed");
    hs::AllowedHosts allowed;
    for (const auto& name : a.at("names")) allowed.names.insert(name.get<std::string>());
    allowed.port = a.at("port").get<std::int64_t>();
    for (const auto& port : a.at("additionalPorts")) allowed.additional_ports.push_back(port.get<std::int64_t>());
    for (const auto& c : fixture().at("hosts")) {
        const auto input = optional_string(c.at("input"));
        const auto header = input ? std::optional<std::string>(to_latin1(*input)) : std::nullopt;
        const bool actual = hs::is_allowed_host(header ? std::optional<std::string_view>(*header) : std::nullopt, allowed);
        if (actual != c.at("output").get<bool>()) std::fprintf(stderr, "  host %s\n", c.at("input").dump().c_str());
        LAPILLI_CHECK_EQ(actual, c.at("output").get<bool>());
    }
}

LAPILLI_TEST("AllowedHostsResolver builds the same names and refreshes every 60 s") {
    std::int64_t now = 0;
    int detections = 0;
    hs::AllowedHostsResolver resolve({17590, {17643}, "Kiosk.LAN",
                                      [&detections] {
                                          ++detections;
                                          return std::vector<std::string>{"192.168.1.5", "10.0.0.7"};
                                      },
                                      [&now] { return now; }});
    const auto value = resolve();
    const auto& expected = fixture().at("resolvedHosts");
    lapilli::Json names = lapilli::Json::array();
    for (const auto& name : value.names) names.push_back(name);
    LAPILLI_CHECK_EQ(names, expected.at("names"));
    LAPILLI_CHECK_EQ(value.port, expected.at("port").get<std::int64_t>());
    LAPILLI_CHECK_EQ(value.additional_ports.size(), std::size_t{1});
    now = 59'999;
    resolve();
    LAPILLI_CHECK_EQ(detections, 1);
    now = 60'000;
    resolve();
    LAPILLI_CHECK_EQ(detections, 2);
}

LAPILLI_TEST("local_ipv4_addresses lists no loopback address") {
    for (const auto& address : hs::local_ipv4_addresses()) LAPILLI_CHECK(!hs::is_loopback_address(address));
}

LAPILLI_TEST("resolve_allowed_origin and assert_origin_allowlist match the Node checks") {
    std::vector<std::string> allowlist;
    for (const auto& origin : fixture().at("originAllowlist")) allowlist.push_back(origin.get<std::string>());
    for (const auto& c : fixture().at("origins")) {
        const auto input = optional_string(c.at("input"));
        const auto actual = hs::resolve_allowed_origin(input ? std::optional<std::string_view>(*input) : std::nullopt, allowlist);
        LAPILLI_CHECK_EQ(actual ? lapilli::Json(*actual) : lapilli::Json(nullptr), c.at("output"));
    }
    for (const auto& c : fixture().at("originEntries")) {
        std::string error;
        try {
            hs::assert_origin_allowlist({c.at("entry").get<std::string>()});
        } catch (const hs::OriginAllowlistError& e) {
            error = e.what();
        }
        const std::string expected = c.contains("error") ? c.at("error").get<std::string>() : std::string();
        if (error != expected) std::fprintf(stderr, "  entry %s\n", c.at("entry").dump().c_str());
        LAPILLI_CHECK_EQ(error, expected);
    }
}

LAPILLI_TEST("hit_rate_limit matches hitRateLimit step by step") {
    const auto& r = fixture().at("rateLimit");
    const hs::RateLimitPolicy policy{r.at("policy").at("limit").get<std::int64_t>(), r.at("policy").at("windowMs").get<std::int64_t>()};
    hs::RateLimitBuckets buckets;
    for (const auto& step : r.at("steps")) {
        const auto result = hs::hit_rate_limit(buckets, step.at("key").get<std::string>(), step.at("now").get<std::int64_t>(), policy);
        LAPILLI_CHECK_EQ(result.allowed, step.at("output").at("allowed").get<bool>());
        LAPILLI_CHECK_EQ(result.retry_after_sec, step.at("output").at("retryAfterSec").get<std::int64_t>());
    }
}

LAPILLI_TEST("RateLimiter sweeps stale buckets and counts unknown addresses together") {
    hs::RateLimiter limiter({2, 1000});
    LAPILLI_CHECK(limiter.hit("unknown", 5000).allowed);
    LAPILLI_CHECK(limiter.hit("unknown", 5001).allowed);
    LAPILLI_CHECK(!limiter.hit("unknown", 5002).allowed);
    LAPILLI_CHECK(limiter.hit("10.0.0.1", 5003).allowed);
    LAPILLI_CHECK(limiter.hit("unknown", 6002).allowed);
}

LAPILLI_TEST("build_security_headers and secure_context_script match the Node output") {
    const auto& h = fixture().at("securityHeaders");
    lapilli::Json actual = lapilli::Json::array();
    for (const auto& [name, value] : hs::build_security_headers(h.at("nonce").get<std::string>())) {
        actual.push_back(lapilli::Json::array({name, value}));
    }
    LAPILLI_CHECK_EQ(actual, h.at("output"));
    LAPILLI_CHECK_EQ(hs::secure_context_script(), fixture().at("secureContextScript").get<std::string>());
    const auto nonce = hs::new_script_nonce();
    LAPILLI_CHECK_EQ(nonce.size(), std::size_t{24});
    LAPILLI_CHECK(lapilli::crypto::base64_decode(nonce).has_value());
    LAPILLI_CHECK(nonce != hs::new_script_nonce());
}

LAPILLI_TEST("classify_transport matches classifyTransport") {
    for (const auto& c : fixture().at("transports")) {
        const auto& f = c.at("facts");
        const hs::TransportFacts facts{f.at("tls").get<bool>(), f.at("forwarded").get<bool>(), optional_string(f.at("remoteAddress"))};
        LAPILLI_CHECK_EQ(std::string(hs::to_string(hs::classify_transport(facts))), c.at("output").get<std::string>());
    }
    LAPILLI_CHECK(hs::has_forwarded_headers([](std::string_view name) { return name == "cf-ray"; }));
    LAPILLI_CHECK(!hs::has_forwarded_headers([](std::string_view name) { return name == "host"; }));
}

LAPILLI_TEST("LAN route tables match lan-routes.ts") {
    for (const auto& c : fixture().at("routes")) {
        const auto method = c.at("method").get<std::string>();
        const auto path = c.at("path").get<std::string>();
        const bool ok = hs::is_sensitive_route(path) == c.at("sensitive").get<bool>() &&
                        hs::requires_request_nonce(method, path) == c.at("nonce").get<bool>() &&
                        hs::is_rate_limited_route(method, path) == c.at("rateLimited").get<bool>();
        if (!ok) std::fprintf(stderr, "  route %s %s\n", method.c_str(), c.at("path").dump().c_str());
        LAPILLI_CHECK(ok);
    }
}

LAPILLI_TEST("ChallengeStore and RequestNonceStore consume once and expire") {
    std::int64_t now = 1000;
    hs::ChallengeStore challenges(100, [&now] { return now; });
    LAPILLI_CHECK_EQ(challenges.put("c1"), std::int64_t{1100});
    LAPILLI_CHECK(!challenges.consume("unknown"));
    LAPILLI_CHECK(challenges.consume("c1"));
    LAPILLI_CHECK(!challenges.consume("c1"));
    challenges.put("c2");
    now = 1100;
    LAPILLI_CHECK(challenges.consume("c2")); // expiresAt >= now は有効
    challenges.put("c3");
    now = 1201;
    LAPILLI_CHECK(!challenges.consume("c3"));

    hs::RequestNonceStore nonces(hs::kRequestNonceTtlMs, [&now] { return now; });
    const auto issued = nonces.issue();
    LAPILLI_CHECK_EQ(issued.nonce.size(), std::size_t{43});
    LAPILLI_CHECK_EQ(issued.expires_at, now + hs::kRequestNonceTtlMs);
    LAPILLI_CHECK(nonces.is_outstanding(issued.nonce));
    LAPILLI_CHECK(hs::consume_request_nonce(nonces, std::nullopt) == hs::RequestNonceOutcome::missing);
    LAPILLI_CHECK(hs::consume_request_nonce(nonces, std::string_view()) == hs::RequestNonceOutcome::missing);
    LAPILLI_CHECK(hs::consume_request_nonce(nonces, std::string_view(issued.nonce)) == hs::RequestNonceOutcome::accepted);
    LAPILLI_CHECK(!nonces.is_outstanding(issued.nonce));
    LAPILLI_CHECK(hs::consume_request_nonce(nonces, std::string_view(issued.nonce)) == hs::RequestNonceOutcome::rejected);
    const auto late = nonces.issue();
    now += hs::kRequestNonceTtlMs + 1;
    LAPILLI_CHECK(!nonces.is_outstanding(late.nonce));
    LAPILLI_CHECK(hs::consume_request_nonce(nonces, std::string_view(late.nonce)) == hs::RequestNonceOutcome::rejected);
}
