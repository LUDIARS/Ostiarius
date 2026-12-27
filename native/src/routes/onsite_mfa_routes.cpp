// Domain: onsite-mfa
#include "routes/onsite_mfa_routes.hpp"

#include "http_security/lan_guard.hpp"
#include "routes/cernere_nonce.hpp"
#include "routes/face_routes.hpp"
#include "routes/passkey_routes.hpp"
#include "server/app.hpp"
#include "server/form.hpp"

namespace ostiarius::routes {

using lapilli::Json;
using server::Context;
using server::error_response;
using server::json_response;
using server::Response;

namespace {

Response open_session(onsite_mfa::SessionStore& sessions, Context& context) {
    const auto nonce = cernere_nonce(context.request);
    if (!nonce) return error_response("bad_request", 400);
    const auto result = onsite_mfa::open_onsite_mfa_session(sessions, *nonce);
    if (const auto* refusal = std::get_if<onsite_mfa::OpenRefusal>(&result)) return error_response(onsite_mfa::to_string(*refusal), 409);
    const auto& opened = std::get<onsite_mfa::Opened>(result);
    return json_response(Json{{"sessionId", opened.session_id}, {"expiresAt", opened.expires_at}}, 202);
}

Json view_json(const std::optional<onsite_mfa::View>& view) { return view ? view->to_json() : Json(nullptr); }

Response session_closed(const OnsiteMfaKioskDeps& deps, const std::string& session_id) {
    return json_response(Json{{"error", "mfa_session_closed"}, {"mfa", view_json(deps.completion.sessions.view(session_id))}}, 409);
}

bool is_waiting(const OnsiteMfaKioskDeps& deps, const std::string& session_id) {
    const auto view = deps.completion.sessions.view(session_id);
    return view && view->state == "waiting";
}

Response current_session(const OnsiteMfaKioskDeps& deps) {
    const auto* active = deps.completion.sessions.active();
    return json_response(
        Json{{"session", active ? Json{{"sessionId", active->session_id}, {"expiresAt", active->expires_at}} : Json(nullptr)}});
}

Response face_frame(const OnsiteMfaKioskDeps& deps, Context& context) {
    const std::string session_id = context.param("sessionId");
    if (!is_waiting(deps, session_id)) return session_closed(deps, session_id);
    const auto form = server::parse_form(context.request);
    const auto identity_session_id = form.field("identitySessionId");
    const auto frame = form.file("frame");
    if (!identity_session_id || !frame || frame->bytes.size() > kMaxFrameBytes) return error_response("bad_request", 400);
    std::optional<face::FaceFrameResult> result;
    try {
        result = deps.flow.process(*identity_session_id, frame->bytes);
    } catch (const std::runtime_error&) {
        return error_response("face_disabled", 409);
    }
    if (!result) return error_response("session_expired", 410);
    Json body = result->public_json();
    if (!result->subject) return json_response(body);
    const auto& subject = *result->subject;
    auto completed = onsite_mfa::complete_onsite_mfa(deps.completion, session_id,
                                                     {subject.user_id, std::string(subject.method()), std::string(subject.assurance())});
    if (!completed) completed = deps.completion.sessions.view(session_id);
    body["mfa"] = view_json(completed);
    return json_response(body);
}

Response passkey_finish(const OnsiteMfaKioskDeps& deps, Context& context) {
    const std::string session_id = context.param("sessionId");
    const auto verified = deps.passkey.verify_assertion(server::json_body(context.request));
    if (const auto* refused = std::get_if<checkin::JsonResponse>(&verified)) return to_response(*refused);
    const auto& assertion = std::get<checkin::VerifiedAssertion>(verified);
    // begin で結び付けた MFA セッション以外には使わせない。
    if (assertion.session_id != session_id) return error_response("challenge_mismatch", 400);
    const auto completed = onsite_mfa::complete_onsite_mfa(deps.completion, session_id, {assertion.user_id, "passkey", "medium"});
    if (!completed) return session_closed(deps, session_id);
    return json_response(Json{{"mfa", completed->to_json()}});
}

} // namespace

void add_onsite_mfa_routes(server::Router& router, onsite_mfa::SessionStore& sessions) {
    const auto on_lan = [](Context& context, auto handler) {
        auto out = http_security::is_lan(server::transport_facts(context.request)) ? handler() : error_response("lan_required", 403);
        return out.set("cache-control", "no-store");
    };
    router.post("/api/mfa/onsite/sessions",
                [on_lan, &sessions](Context& context) { return on_lan(context, [&] { return open_session(sessions, context); }); });
    router.get("/api/mfa/onsite/sessions/:sessionId", [on_lan, &sessions](Context& context) {
        return on_lan(context, [&] {
            const auto view = sessions.view(context.param("sessionId"));
            return view ? json_response(view->to_json()) : error_response("session_not_found", 404);
        });
    });
}

void add_onsite_mfa_kiosk_routes(server::Router& router, const OnsiteMfaKioskDeps& deps) {
    const auto authorized = [deps](auto handler) -> server::Handler {
        return [deps, handler](Context& context) {
            auto out = deps.authorization.is_authorized(context.request) ? handler(deps, context) : error_response("kiosk_unauthorized", 401);
            return out.set("cache-control", "no-store");
        };
    };
    router.get("/kiosk/mfa/current", authorized([](const OnsiteMfaKioskDeps& d, Context&) { return current_session(d); }));
    router.post("/kiosk/mfa/:sessionId/face/frame", authorized(face_frame));
    router.post("/kiosk/mfa/:sessionId/passkey/begin", authorized([](const OnsiteMfaKioskDeps& d, Context& context) {
        const std::string session_id = context.param("sessionId");
        return is_waiting(d, session_id) ? to_response(d.passkey.begin(session_id)) : session_closed(d, session_id);
    }));
    router.post("/kiosk/mfa/:sessionId/passkey/finish", authorized(passkey_finish));
}

} // namespace ostiarius::routes
