// Domain: service-link
#include "config/service_link_config.hpp"

#include <algorithm>

#include "config/config.hpp"
#include "lapilli/text.hpp"

namespace ostiarius::config {

namespace {

std::string value(const Env& env, std::string_view key) {
    const auto raw = env(key);
    return raw ? lapilli::text::js_trim(*raw) : std::string();
}

/** 環境変数で、改行を \\n の 2 文字で渡した PEM を戻す。 */
std::string pem_value(const Env& env, std::string_view key) {
    std::string pem = value(env, key);
    for (std::size_t at = 0; (at = pem.find("\\n", at)) != std::string::npos; ++at) pem.replace(at, 2, "\n");
    return pem;
}

bool is_sha256_hex(std::string_view text) {
    return text.size() == 64 && std::ranges::all_of(text, [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
}

} // namespace

std::optional<ServiceLinkConfig> resolve_service_link_config(const Env& env, bool has_project_credentials) {
    ServiceLinkConfig config{.service = value(env, "OSTIARIUS_SERVICE_LINK_NAME"),
                             .private_key_pem = pem_value(env, "OSTIARIUS_SERVICE_LINK_KEY"),
                             .cernere_key_sha256 = value(env, "CERNERE_SERVICE_LINK_SHA256"),
                             .cernere_url = value(env, "CERNERE_SERVICE_LINK_URL")};
    if (config.private_key_pem.empty()) return std::nullopt;
    if (config.service.empty()) config.service = "ostiarius";
    if (!is_sha256_hex(config.cernere_key_sha256)) {
        throw ConfigError("OSTIARIUS_SERVICE_LINK_KEY requires CERNERE_SERVICE_LINK_SHA256 (64 lower-case hex digits)");
    }
    if (!config.cernere_url.empty() && !config.cernere_url.starts_with("wss://")) {
        throw ConfigError("CERNERE_SERVICE_LINK_URL must start with wss://");
    }
    if (!has_project_credentials) {
        throw ConfigError("OSTIARIUS_SERVICE_LINK_KEY requires CERNERE_PROJECT_CLIENT_ID and CERNERE_PROJECT_CLIENT_SECRET");
    }
    return config;
}

} // namespace ostiarius::config
