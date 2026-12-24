// Domain: lan-https-endpoint
#include "config/tls_config.hpp"

#include <vector>

#include "lapilli/text.hpp"
#include "contracts/contract_runtime.hpp" /* augur-inject:import:d2579161 */
#include "../contracts/resolve_tls_config.hpp" /* augur-inject:contract-predicate:e57884fa */

namespace ostiarius::config {

namespace {

std::string value(const Env& env, std::string_view key) {
    const auto raw = env(key);
    return raw ? lapilli::text::js_trim(*raw) : std::string();
}

bool is_alnum(char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }

} // namespace

bool is_dns_hostname(std::string_view text) {
    // /^(?=.{1,253}$)(?:LABEL\.)*LABEL$/i, LABEL = [a-z0-9](?:[a-z0-9-]{0,61}[a-z0-9])?
    if (text.empty() || text.size() > 253) return false;
    for (const auto& label : lapilli::text::split(text, '.')) {
        if (label.empty() || label.size() > 63) return false;
        if (!is_alnum(label.front()) || !is_alnum(label.back())) return false;
        for (const char c : label) {
            if (!is_alnum(c) && c != '-') return false;
        }
    }
    return true;
}

TlsConfig resolve_tls_config(const Env& env) { return ::augur::invoke_observed(::augur::ContractSpec{"C-7", "afe33f6b", "src/config/tls_config.cpp:34"}, ostiarius::contracts::resolve_tls_config_checks, [&]() -> TlsConfig { /* augur-inject:contract-wrap:afe33f6b */
    std::string mode = value(env, "OSTIARIUS_TLS_MODE");
    if (mode.empty()) mode = "off";
    if (mode == "off") return {};
    if (mode != "required") throw TlsConfigError("OSTIARIUS_TLS_MODE must be \"off\" or \"required\"");

    TlsConfig config{.enabled = true,
                     .hostname = value(env, "OSTIARIUS_LAN_HOSTNAME"),
                     .certificate_pem = value(env, "OSTIARIUS_TLS_CERTIFICATE_PEM"),
                     .private_key_pem = value(env, "OSTIARIUS_TLS_PRIVATE_KEY_PEM")};
    std::vector<std::string> missing;
    if (config.hostname.empty()) missing.emplace_back("OSTIARIUS_LAN_HOSTNAME");
    if (config.certificate_pem.empty()) missing.emplace_back("OSTIARIUS_TLS_CERTIFICATE_PEM");
    if (config.private_key_pem.empty()) missing.emplace_back("OSTIARIUS_TLS_PRIVATE_KEY_PEM");
    if (!missing.empty()) {
        throw TlsConfigError("Ostiarius TLS configuration is incomplete: missing " + lapilli::text::js_join(missing, ", "));
    }
    if (!is_dns_hostname(config.hostname)) {
        throw TlsConfigError("OSTIARIUS_LAN_HOSTNAME must be a DNS hostname without a scheme, port, or path");
    }
    return config;
}, env); /* augur-inject:contract-end:afe33f6b */ }

std::optional<std::int64_t> resolve_lan_https_port(std::optional<std::string_view> value, double primary_port,
                                                   bool tls_enabled) {
    if (!value) return std::nullopt;
    const std::string trimmed = lapilli::text::js_trim(*value);
    if (trimmed.empty()) return std::nullopt;
    if (!tls_enabled) throw TlsConfigError("OSTIARIUS_LAN_HTTPS_PORT requires TLS_MODE=required");
    for (const char c : trimmed) {
        if (c < '0' || c > '9') throw TlsConfigError("Invalid OSTIARIUS_LAN_HTTPS_PORT");
    }
    // Number(value): 先頭の 0 を除いた桁数が 6 を超えれば 65535 より大きい。
    const auto first = trimmed.find_first_not_of('0');
    const std::string_view digits = first == std::string::npos ? std::string_view("0") : std::string_view(trimmed).substr(first);
    std::int64_t port = 65536;
    if (digits.size() <= 6) {
        port = 0;
        for (const char c : digits) port = port * 10 + (c - '0');
    }
    if (port < 1 || port > 65535 || static_cast<double>(port) == primary_port) {
        throw TlsConfigError("LAN HTTPS port must be distinct and within 1..65535");
    }
    return port;
}

} // namespace ostiarius::config
