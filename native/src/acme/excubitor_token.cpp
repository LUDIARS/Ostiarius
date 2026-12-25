// Domain: tls-acme-dns01
#include "acme/excubitor_token.hpp"

#include <filesystem>
#include <stdexcept>

#include "lapilli/fs.hpp"
#include "lapilli/json.hpp"
#include "lapilli/text.hpp"
#include "lapilli/url.hpp"
#include "server/message.hpp"

namespace ostiarius::acme {

using lapilli::Json;

namespace {

constexpr const char* kVaultKey = "CLIENT_SECRET";
constexpr int kTimeoutMs = 10'000;
constexpr std::size_t kMaxTokenBytes = 64 * 1024;

std::string trimmed(const config::Env& env, std::string_view name) { return lapilli::text::js_trim(env(name).value_or("")); }

/** 同じホストの Excubitor だけを相手にする。localhost は名前を引かずに 127.0.0.1 と読む。 */
lapilli::url::Url agent_url(const config::Env& env) {
    const std::string endpoint = trimmed(env, "EXCUBITOR_URL");
    if (endpoint.empty()) throw std::runtime_error("EXCUBITOR_URL is required to obtain the Cloudflare token from Excubitor");
    auto url = lapilli::url::parse(endpoint);
    if (!url) throw std::runtime_error("Invalid EXCUBITOR_URL");
    if (url->hostname == "localhost") url->hostname = "127.0.0.1";
    const bool is_loopback = url->hostname == "127.0.0.1" || url->hostname == "[::1]";
    if ((url->protocol != "http:" && url->protocol != "https:") || !is_loopback || !url->username.empty() || !url->password.empty() ||
        !url->search.empty() || !url->hash.empty() || url->pathname != "/") {
        throw std::runtime_error("EXCUBITOR_URL must be a numeric loopback HTTP(S) origin");
    }
    return *std::move(url);
}

std::filesystem::path default_token_path(const config::Env& env) {
    for (const char* name : {"APPDATA", "XDG_CONFIG_HOME"}) {
        if (const auto dir = env(name).value_or(""); !dir.empty()) return lapilli::fs::from_utf8(dir) / "Excubitor" / "secret-agent.token";
    }
#ifdef _WIN32
    const char* home = "USERPROFILE";
#else
    const char* home = "HOME";
#endif
    return lapilli::fs::from_utf8(env(home).value_or("")) / ".config" / "Excubitor" / "secret-agent.token";
}

std::string agent_token(const config::Env& env) {
    std::string token = trimmed(env, "EXCUBITOR_AGENT_TOKEN");
    if (!token.empty()) return token;
    const std::string path = trimmed(env, "EXCUBITOR_AGENT_TOKEN_PATH");
    try {
        token = lapilli::text::js_trim(lapilli::fs::read_file_or_throw(path.empty() ? default_token_path(env) : lapilli::fs::from_utf8(path), kMaxTokenBytes));
    } catch (const std::exception&) {
        throw std::runtime_error("Cannot read the existing Excubitor agent token; check EXCUBITOR_AGENT_TOKEN_PATH");
    }
    if (token.empty()) throw std::runtime_error("Excubitor agent token is empty");
    return token;
}

} // namespace

std::string resolve_cloudflare_token(const config::Env& env, const server::Fetch& fetch) {
    const std::string direct = trimmed(env, "CLOUDFLARE_DNS_API_TOKEN");
    if (!direct.empty()) return direct;
    const auto url = agent_url(env);
    portus::FetchRequest request;
    request.method = "POST";
    request.timeout_ms = kTimeoutMs;
    request.headers = {{"Authorization", "Bearer " + agent_token(env)}, {"Content-Type", "application/json"}};
    request.body = lapilli::json::stringify(Json{{"service", "ostiarius-acme"}, {"keys", Json::array({kVaultKey})}});
    portus::FetchResponse response;
    try {
        response = fetch(url.origin() + "/api/v1/secrets/resolve", request);
    } catch (const std::exception&) {
        throw std::runtime_error("Excubitor secret-agent connection failed; no fallback to Infisical");
    }
    if (!response.ok()) {
        throw std::runtime_error("Excubitor secret-agent returned HTTP " + std::to_string(response.status) + "; check Os Vault binding and agent authentication");
    }
    const auto body = lapilli::json::try_parse(response.body);
    const auto* secrets = server::field(body, "secrets");
    const std::string token = secrets ? lapilli::text::js_trim(server::string_field(*secrets, kVaultKey).value_or("")) : std::string();
    if (server::string_field(body, "source") != "vault" || token.empty()) throw std::runtime_error("Excubitor did not return the required Os Vault token");
    return token;
}

} // namespace ostiarius::acme
