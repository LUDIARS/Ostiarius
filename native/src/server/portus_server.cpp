// Domain: native-runtime
#include "server/portus_server.hpp"

#include <string>
#include <utility>
#include <vector>

#include "http_security/security_headers.hpp"

namespace ostiarius::server {

namespace {

/** 外部への HTTP を待つハンドラがあるので、Portus の既定 (4) より多めに持つ。実行権は 1 つなので計算は並ばない。 */
constexpr std::size_t kWorkerThreads = 16;
/** node:http の既定と同じ。 */
constexpr int kKeepAliveTimeoutMs = 5000;

constexpr const char* kNonceKey = "nonce";
constexpr const char* kCorsKey = "cors";

struct LargeBody {
    const char* path;
    std::size_t bytes;
};

/** 画像を受ける経路。ここに無い経路は kDefaultBodyBytes まで。 */
constexpr LargeBody kLargeBodies[] = {
    {"/identity/face/frame", kFrameBodyBytes},   {"/kiosk/identity/face/frame", kFrameBodyBytes},
    {"/kiosk/mfa/{id}/face/frame", kFrameBodyBytes}, {"/identity/enroll/frame", kFrameBodyBytes},
    {"/identity/enroll/photo", kPhotoBodyBytes},
};

Request to_request(const portus::RequestContext& ctx, bool is_tls) {
    Request out;
    out.method = ctx.method;
    out.target = ctx.target;
    out.headers = ctx.headers;
    out.body = ctx.body;
    if (!ctx.remote_addr.empty()) out.remote_address = ctx.remote_addr;
    if (!ctx.local_addr.empty()) out.local_address = ctx.local_addr;
    out.tls = is_tls;
    out.disconnected = ctx.disconnected;
    return out;
}

portus::Reply to_reply(Response response) {
    return {response.status, std::move(response.body), std::move(response.headers)};
}

App::Admitted admitted_of(const portus::RequestContext& ctx) {
    App::Admitted out;
    // admit が同じターゲットを読めた後にだけ来る。
    out.target = parse_request_target(ctx.target).value_or(RequestTarget{});
    if (const auto* nonce = ctx.state.find(kNonceKey)) out.script_nonce = nonce->as_string();
    if (const auto* origin = ctx.state.find(kCorsKey)) out.cors_origin = origin->as_string();
    return out;
}

/** 経路のハンドラを通らない応答にも、防御ヘッダを付ける。 */
portus::Reply guarded(const App& app, Response response) {
    App::Admitted fresh;
    fresh.script_nonce = http_security::new_script_nonce();
    return to_reply(app.refuse(std::move(response), fresh));
}

} // namespace

std::unique_ptr<portus::HttpServer> make_portus_server(portus::EventLoop& loop, App& app,
                                                       std::shared_ptr<const portus::TlsServerContext> tls) {
    const bool is_tls = tls != nullptr;
    const portus::Handler handler = [&app, is_tls](portus::RequestContext& ctx) {
        return to_reply(app.handle(to_request(ctx, is_tls), admitted_of(ctx)));
    };
    portus::HttpServerOptions options;
    for (const auto& [path, bytes] : kLargeBodies) {
        options.routes.push_back(portus::RouteDef("POST", path, handler).with_body_limit(bytes).without_body_merge());
    }
    for (const char* method : {"GET", "HEAD", "POST", "PUT", "PATCH", "DELETE", "OPTIONS"}) {
        options.routes.push_back(portus::RouteDef(method, "/{rest:*}", handler).without_body_merge());
    }
    options.routing.strict_paths = true;
    options.max_body_bytes = kDefaultBodyBytes;
    options.max_route_body_bytes = kPhotoBodyBytes;
    options.worker_threads = kWorkerThreads;
    options.keep_alive_timeout_ms = kKeepAliveTimeoutMs;
    options.tls = std::move(tls);
    options.admit = [&app, is_tls](portus::RequestContext& ctx) -> std::optional<portus::Reply> {
        auto result = app.admit(to_request(ctx, is_tls));
        if (auto* refused = std::get_if<Response>(&result)) return to_reply(std::move(*refused));
        const auto& admitted = std::get<App::Admitted>(result);
        ctx.state.set(kNonceKey, admitted.script_nonce);
        if (admitted.cors_origin) ctx.state.set(kCorsKey, *admitted.cors_origin);
        return std::nullopt;
    };
    options.not_found = [&app](const portus::RequestHead&) { return guarded(app, error_response("not_found", 404)); };
    options.body_too_large = [&app](const portus::RequestHead&) { return guarded(app, error_response("payload_too_large", 413)); };
    options.internal_error = [&app](const portus::RequestHead&) { return guarded(app, text_response("Internal Server Error", 500)); };
    return std::make_unique<portus::HttpServer>(loop, std::move(options));
}

} // namespace ostiarius::server
