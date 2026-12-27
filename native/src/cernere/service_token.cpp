// Domain: cernere-integration
#include "cernere/service_token.hpp"

#include <algorithm>
#include <memory>

#include "cernere/shared_token.hpp"
#include "server/message.hpp"

namespace ostiarius::cernere {

namespace {

using lapilli::Json;

/** 期限ぎりぎりの token を配らないための猶予。 */
constexpr double kExpirySkewMs = 60'000;
/** expiresIn が欠けた応答を無期限にしない。 */
constexpr double kFallbackTtlMs = 5 * 60'000;

TimedToken login(const ServiceTokenOptions& options, const server::Fetch& fetch, const http_security::Clock& now) {
    portus::FetchRequest request;
    request.timeout_ms = server::kScreenTimeoutMs;
    request.method = "POST";
    request.headers = {{"content-type", "application/json"}};
    request.body = lapilli::json::stringify(Json{{"grant_type", "project_credentials"},
                                                 {"client_id", options.client_id},
                                                 {"client_secret", options.client_secret}});
    const auto response = fetch(options.cernere_base_url + "/api/auth/login", request);
    if (!response.ok()) throw ServiceTokenError("cernere project login failed: HTTP " + std::to_string(response.status));
    const auto body = lapilli::json::try_parse(response.body);
    const auto token = server::string_field(body, "accessToken");
    if (!token || token->empty()) throw ServiceTokenError("cernere project login returned no accessToken");
    const auto* expires_in = server::field(body, "expiresIn");
    const double seconds = expires_in && expires_in->is_number() ? lapilli::json::js_number_value(*expires_in) : 0;
    const double ttl = seconds > 0 ? seconds * 1000 : kFallbackTtlMs;
    return {*token, static_cast<double>(now()) + std::max(ttl - kExpirySkewMs, 0.0)};
}

} // namespace

ServiceTokenProvider make_service_token_provider(ServiceTokenOptions options, server::Fetch fetch, server::Turn& turn,
                                                 http_security::Clock now) {
    const auto shared = std::make_shared<SharedToken>(
        turn, now, [options = std::move(options), fetch = std::move(fetch), now] { return login(options, fetch, now); });
    return [shared] { return shared->get(); };
}

ServiceTokenProvider static_service_token_provider(std::string token) {
    return [token = std::move(token)] { return token; };
}

} // namespace ostiarius::cernere
