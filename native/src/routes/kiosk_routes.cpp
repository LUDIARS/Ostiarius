// Domain: checkin-verification
#include "routes/kiosk_routes.hpp"

#include "http_security/security_headers.hpp"
#include "portus/url.hpp"
#include "qr/qr_code.hpp"
#include "routes/passkey_routes.hpp"
#include "server/url_encode.hpp"
#include "server/web_assets.hpp"

namespace ostiarius::routes {

using lapilli::Json;
using server::Context;
using server::error_response;
using server::Response;

namespace {

constexpr std::size_t kProximityBodyBytes = 32'768;

/** kiosk の応答に付けるヘッダ (PROTECTED_HEADERS)。 */
Response protect(Response response) {
    response.set("cache-control", "no-store").set("referrer-policy", "no-referrer").set("x-content-type-options", "nosniff");
    return response;
}

Response kiosk_page(const KioskRouteDeps& deps, Context& context) {
    std::string cookie;
    const auto token = context.request.header("x-ostiarius-kiosk");
    if (token && !token->empty()) {
        // 共有 token → cookie の交換は loopback か TLS のときだけ (平文 LAN では token を受けない)。
        auto established = deps.authorization.establish_browser_session(context.request);
        if (established.result == kiosk::SessionResult::secure_transport_required) {
            return protect(error_response("secure_transport_required", 403));
        }
        if (established.result != kiosk::SessionResult::established) return protect(error_response("kiosk_unauthorized", 401));
        cookie = std::move(established.set_cookie);
    } else if (!deps.authorization.is_authorized(context.request)) {
        return protect(error_response("kiosk_unauthorized", 401));
    }
    auto page = protect(server::html_response(server::fill_template(server::web_kiosk_html(), {{"script_nonce", context.script_nonce}})));
    if (!cookie.empty()) page.append("set-cookie", std::move(cookie));
    return page;
}

/** 処理中の印。例外で抜けても外す。 */
class BusyMark {
public:
    BusyMark(BusySessions& busy, const std::string& id) : busy_(busy), id_(id) { busy_.insert(id_); }
    ~BusyMark() { busy_.erase(id_); }
    BusyMark(const BusyMark&) = delete;
    BusyMark& operator=(const BusyMark&) = delete;

private:
    BusySessions& busy_;
    std::string id_;
};

/** /kiosk/proximity の下に共通の検査。通れば nullopt。 */
std::optional<Response> refuse_proximity(const ProximityRouteDeps& deps, const server::Request& request) {
    if (!deps.authorization.is_authorized(request)) return error_response("kiosk_unauthorized", 401);
    if (request.method == "GET" || request.method == "HEAD") return std::nullopt;
    if (request.header("origin") != deps.pwa_origin || !request.header("content-type").value_or("").starts_with("application/json")) {
        return error_response("origin_required", 403);
    }
    if (request.body.size() > kProximityBodyBytes) return server::text_response("Payload Too Large", 413).set("content-type", "text/plain;charset=UTF-8");
    return std::nullopt;
}

bool is_origin_allowed(const ProximityRouteDeps& deps, const server::Request& request) {
    return proximity_origin_allowed(request.tls, request.header("host").value_or(""), deps.pwa_origin, deps.rp_id);
}

Response run_proximity(const ProximityRouteDeps& deps, BusySessions& busy, Context& context) {
    if (!is_origin_allowed(deps, context.request)) return error_response("origin_not_supported", 409);
    const std::string id = context.param("sessionId");
    const auto is_open = [&deps, &id] {
        const auto* session = deps.sessions.get(id);
        return session != nullptr && session->state != kiosk::IdentityState::issued;
    };
    if (!is_open()) return error_response("session_closed", 410);
    if (busy.contains(id)) return error_response("session_busy", 409);
    const BusyMark mark(busy, id);
    const auto& action = context.param("action");
    if (action == "begin") return to_response(deps.passkey.begin(id, true));
    if (action == "finish") return to_response(deps.passkey.finish(server::json_body(context.request), id, is_open));
    return error_response("unknown_action", 404);
}

} // namespace

bool proximity_origin_allowed(bool is_tls, std::string_view host, std::string_view expected_origin, std::string_view rp_id) {
    portus::Url url;
    portus::Url expected;
    if (!portus::parse_url((is_tls ? "https://" : "http://") + std::string(host), url)) return false;
    if (!portus::parse_url(std::string(expected_origin), expected)) return false;
    const bool is_secure = is_tls || url.host == "localhost";
    return is_secure && url.origin() == expected.origin() && (url.host == rp_id || url.host.ends_with("." + std::string(rp_id)));
}

void add_kiosk_routes(server::Router& router, const KioskRouteDeps& deps) {
    router.get("/kiosk/passkey-qr/:sessionId", [deps](Context& context) {
        if (!deps.authorization.is_authorized(context.request)) return error_response("kiosk_unauthorized", 401);
        const auto& session_id = context.param("sessionId");
        if (deps.sessions.get(session_id) == nullptr) return error_response("session_expired", 410);
        Response out;
        out.body = qr::to_svg(qr::encode(deps.pwa_origin + "/checkin?nonce=" + server::encode_uri_component(session_id)));
        out.set("content-type", "image/svg+xml");
        return protect(std::move(out));
    });
    router.get("/kiosk", [deps](Context& context) { return kiosk_page(deps, context); });
}

void add_proximity_routes(server::Router& router, const ProximityRouteDeps& deps, BusySessions& busy) {
    router.get("/kiosk/proximity/capabilities", [deps](Context& context) {
        auto refused = refuse_proximity(deps, context.request);
        auto out = refused ? std::move(*refused)
                           : server::json_response(Json{{"passkey", is_origin_allowed(deps, context.request)}, {"felica", false}});
        return out.set("cache-control", "no-store");
    });
    router.post("/kiosk/proximity/:sessionId/:action", [deps, &busy](Context& context) {
        auto refused = refuse_proximity(deps, context.request);
        auto out = refused ? std::move(*refused) : run_proximity(deps, busy, context);
        return out.set("cache-control", "no-store");
    });
}

} // namespace ostiarius::routes
