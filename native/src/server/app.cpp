// Domain: native-runtime
#include "server/app.hpp"

#include <algorithm>

#include "http_security/lan_guard.hpp"
#include "http_security/lan_routes.hpp"
#include "http_security/origin_allowlist.hpp"
#include "http_security/security_headers.hpp"
#include "portus/url.hpp"

namespace ostiarius::server {

namespace sec = http_security;

namespace {

constexpr std::string_view kAllowMethods = "GET, POST, OPTIONS";
constexpr std::string_view kAllowHeaders = "content-type, authorization, x-ostiarius-nonce";
/** チェーンを始める画面だけが送る header (chain/screen_chains.hpp の kChainKeyHeader)。尋ねられたときだけ許す。 */
constexpr std::string_view kChainKeyHeader = "x-ostiarius-chain-key";
constexpr std::string_view kCorsMaxAgeSec = "600";
constexpr std::string_view kLanApiAllowHeaders = "content-type";

/** Origin の host (既定ポートは落とす) が要求の Host と同じか。 */
bool is_same_origin(const Request& request, const std::string& origin) {
    portus::Url url;
    return portus::parse_url(origin, url) && url.host_header() == request.header("host").value_or("");
}

std::string allowed_headers(const Request& request) {
    std::string out(kAllowHeaders);
    // ブラウザは、尋ねる header の名前を小文字にして送る。
    if (request.header("access-control-request-headers").value_or("").find(kChainKeyHeader) != std::string::npos) out.append(", ").append(kChainKeyHeader);
    return out;
}

void allow_lan_api_origin(Response& response, const Request& request, const OriginScope& scope) {
    if (request.header("origin") == scope.origins.front()) response.set("access-control-allow-origin", scope.origins.front());
}

/** 公開 origin の画面から施設 LAN へ送る前に、ブラウザが許可を確かめる要求。 */
Response lan_api_preflight(const Request& request, const OriginScope& scope) {
    Response out;
    out.status = 204;
    allow_lan_api_origin(out, request, scope);
    if (request.header("access-control-request-private-network") == "true") out.set("access-control-allow-private-network", "true");
    return out.set("access-control-allow-methods", scope.lan_api_methods)
        .set("access-control-allow-headers", std::string(kLanApiAllowHeaders))
        .set("vary", "Origin, Access-Control-Request-Headers");
}

/** 防御ヘッダ (C-20) と、決めた CORS ヘッダを付ける。 */
Response finish(Response response, const std::string& nonce, const std::optional<std::string>& cors_origin) {
    if (cors_origin) {
        response.set("access-control-allow-origin", *cors_origin);
        response.append("vary", "Origin");
    }
    for (auto& [name, value] : sec::build_security_headers(nonce)) response.set(name, std::move(value));
    if (!response.has("cache-control")) response.set("cache-control", std::string(sec::kDefaultCacheControl));
    return response;
}

} // namespace

sec::TransportFacts transport_facts(const Request& request) {
    return {request.tls,
            sec::has_forwarded_headers([&](std::string_view name) { return request.headers.find(name) != nullptr; }),
            request.remote_address};
}

App::App(Turn& turn, AppOptions options)
    : turn_(turn), options_(std::move(options)), limiter_(options_.rate_limit), nonces_(sec::kRequestNonceTtlMs, options_.now) {
    for (const auto& scope : options_.cors_scopes) sec::assert_origin_allowlist(scope.origins);
    sec::assert_origin_allowlist(options_.cors_origins);
    router_.post(sec::kRequestNoncePath, [this](Context&) {
        const auto issued = nonces_.issue();
        return json_response(lapilli::Json{{"nonce", issued.nonce}, {"expiresAt", issued.expires_at}}).set("cache-control", "no-store");
    });
}

std::optional<Response> App::check_origin(const Request& request, const std::string& path,
                                          std::optional<std::string>& cors_origin) const {
    const auto origin = request.header("origin");
    if (!origin || origin->empty() || is_same_origin(request, *origin)) return std::nullopt;
    const auto scope = std::find_if(options_.cors_scopes.begin(), options_.cors_scopes.end(),
                                    [&](const OriginScope& entry) { return path.starts_with(entry.path_prefix); });
    const bool is_scoped = scope != options_.cors_scopes.end();
    auto allowed = sec::resolve_allowed_origin(*origin, is_scoped ? scope->origins : options_.cors_origins);
    if (!allowed) return error_response("origin_not_allowed", 403);
    if (is_scoped && !scope->lan_api_methods.empty()) return std::nullopt;
    if (request.method == "OPTIONS") {
        Response preflight;
        preflight.status = 204;
        preflight.set("access-control-allow-origin", *allowed)
            .set("access-control-allow-methods", std::string(kAllowMethods))
            .set("access-control-allow-headers", allowed_headers(request))
            .set("access-control-max-age", std::string(kCorsMaxAgeSec))
            .set("vary", "Origin");
        return preflight;
    }
    cors_origin = std::move(allowed);
    return std::nullopt;
}

const OriginScope* App::lan_api_scope(std::string_view path) const {
    for (const auto& scope : options_.cors_scopes) {
        // `/prefix/` の下と、末尾スラッシュの無い `/prefix` そのもの (Hono の `/prefix/*` と同じ)。
        const std::string_view prefix = scope.path_prefix;
        if (!scope.lan_api_methods.empty() && (path.starts_with(prefix) || path == prefix.substr(0, prefix.size() - 1))) return &scope;
    }
    return nullptr;
}

std::optional<Response> App::check_route(const Request& request, const std::string& path) {
    const auto facts = transport_facts(request);
    if (sec::is_rate_limited_route(request.method, path) && sec::classify_transport(facts) != sec::TransportClass::loopback) {
        // アドレス不明はまとめて 1 つの bucket に入れる (別人扱いで上限を回避させない)。
        const auto result = limiter_.hit(request.remote_address.value_or("unknown"), options_.now());
        if (!result.allowed) {
            return error_response("rate_limited", 429).set("retry-after", std::to_string(result.retry_after_sec));
        }
    }
    if (sec::is_sensitive_route(path) && request.method != "OPTIONS") {
        if (!sec::is_lan(facts)) return error_response("lan_only", 403);
        if (sec::classify_transport(facts) == sec::TransportClass::insecure) {
            return error_response("secure_transport_required", 403);
        }
    }
    if (sec::requires_request_nonce(request.method, path)) {
        switch (sec::consume_request_nonce(nonces_, request.header(sec::kRequestNonceHeader))) {
        case sec::RequestNonceOutcome::missing: return error_response("nonce_required", 400);
        case sec::RequestNonceOutcome::rejected: return error_response("nonce_rejected", 409);
        case sec::RequestNonceOutcome::accepted: break;
        }
    }
    return std::nullopt;
}

std::variant<App::Admitted, Response> App::admit(const Request& request) {
    Admitted out;
    out.script_nonce = sec::new_script_nonce();
    auto target = parse_request_target(request.target);
    if (!target) {
        Response bad;
        bad.status = 400;
        return finish(std::move(bad), out.script_nonce, std::nullopt);
    }
    out.target = std::move(*target);
    if (!sec::is_allowed_host(request.header("host"), options_.allowed_hosts())) {
        return finish(error_response("misdirected_host", 421), out.script_nonce, std::nullopt);
    }
    if (auto refused = check_origin(request, out.target.path, out.cors_origin)) {
        return finish(std::move(*refused), out.script_nonce, std::nullopt);
    }
    if (auto refused = check_route(request, out.target.path)) return refuse(std::move(*refused), out);
    return out;
}

Response App::refuse(Response response, const Admitted& admitted) const {
    return finish(std::move(response), admitted.script_nonce, admitted.cors_origin);
}

Response App::handle(const Request& request, const Admitted& admitted) {
    const auto* lan_api = lan_api_scope(admitted.target.path);
    if (lan_api != nullptr && request.method == "OPTIONS") return refuse(lan_api_preflight(request, *lan_api), admitted);
    auto response = dispatch(request, admitted);
    if (lan_api != nullptr) {
        allow_lan_api_origin(response, request, *lan_api);
        response.append("vary", "Origin");
    }
    return refuse(std::move(response), admitted);
}

Response App::dispatch(const Request& request, const Admitted& admitted) {
    Context context{request, admitted.target.path, admitted.target.query, admitted.script_nonce, {}};
    const Handler* handler = router_.match(request.method, context.path, context.params);
    if (handler == nullptr) return error_response("not_found", 404);
    try {
        const Turn::Hold hold(turn_);
        return (*handler)(context);
    } catch (const std::exception& error) {
        if (options_.on_error) options_.on_error(request.method, context.path, error.what());
        return error_response("internal_error", 500);
    }
}

Response App::run(const Request& request) {
    auto admitted = admit(request);
    if (auto* refused = std::get_if<Response>(&admitted)) return std::move(*refused);
    return handle(request, std::get<Admitted>(admitted));
}

} // namespace ostiarius::server
