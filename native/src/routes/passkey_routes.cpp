// Domain: checkin-verification
#include "routes/passkey_routes.hpp"

#include "qr/qr_code.hpp"
#include "routes/checkin_chains.hpp"

namespace ostiarius::routes {

using lapilli::Json;
using server::Context;
using server::error_response;
using server::json_response;
using server::Response;

namespace {

Response unauthorized() { return error_response("kiosk_unauthorized", 401).set("cache-control", "no-store"); }

Response begin_with_session(const IdentityRouteDeps& deps, Context& context) {
    const auto body = server::json_body(context.request);
    if (server::field(body, "sessionId") == nullptr) return to_response(deps.passkey.begin());
    const auto session_id = server::string_field(body, "sessionId");
    if (!session_id || session_id->empty()) {
        return json_response(Json{{"error", "bad_request"}, {"code", "sessionId invalid"}}, 400);
    }
    if (!deps.sessions.touch(*session_id)) return error_response("session_expired", 410);
    return to_response(deps.passkey.begin(session_id));
}

} // namespace

Response to_response(checkin::JsonResponse response) { return json_response(response.body, response.status); }

void add_checkin_routes(server::Router& router, checkin::PasskeyCheckinService& passkey, chain::ScreenChains* chains) {
    router.post("/checkin/begin", [&passkey](Context&) { return to_response(passkey.begin()); });
    router.post("/checkin/finish", [&passkey, chains](Context& context) {
        const auto body = server::json_body(context.request);
        if (chains && chain::ScreenChains::is_chain_request(body)) {
            return chains->start(kPasskeyFinishOperation, context.request.body, chain::owner_of_chain_key(context.request.header(chain::kChainKeyHeader)));
        }
        return to_response(passkey.finish(body));
    });
}

void add_identity_routes(server::Router& router, std::string_view prefix, const IdentityRouteDeps& deps) {
    const std::string base = std::string(prefix) + "/identity";
    router.post(base + "/session", [deps](Context& context) {
        if (!deps.authorization.is_authorized(context.request)) return unauthorized();
        const auto purpose = server::string_field(server::json_body(context.request), "purpose");
        if (purpose != "verify" && purpose != "enroll") return error_response("bad_request", 400).set("cache-control", "no-store");
        const auto created = deps.sessions.create();
        return json_response(Json{{"sessionId", created.session_id}, {"expiresAt", created.expires_at}}).set("cache-control", "no-store");
    });
    router.get(base + "/session/:id", [deps](Context& context) {
        if (!deps.authorization.is_authorized(context.request)) return unauthorized();
        const auto* session = deps.sessions.get(context.param("id"));
        if (session == nullptr) return error_response("session_expired", 410).set("cache-control", "no-store");
        Json body = Json{{"state", kiosk::to_string(session->state)}};
        if (session->method) body["method"] = *session->method;
        return json_response(body).set("cache-control", "no-store");
    });
    // 生徒端末が assertion を返す公開認証面。kiosk token は QR へ載せない。
    router.post(base + "/passkey/begin", [deps](Context& context) { return begin_with_session(deps, context); });
    router.post(base + "/passkey/finish", [deps](Context& context) {
        return to_response(deps.passkey.finish(server::json_body(context.request)));
    });
    router.get(base + "/passkey/register-hint", [deps](Context& context) {
        if (!deps.authorization.is_authorized(context.request)) return unauthorized();
        const std::string url = deps.cernere_frontend_url + "/profile#passkey";
        return json_response(Json{{"registerUrl", url}, {"qrSvg", qr::to_svg(qr::encode(url))}}).set("cache-control", "no-store");
    });
}

} // namespace ostiarius::routes
