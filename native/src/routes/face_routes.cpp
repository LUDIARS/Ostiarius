// Domain: face-verification
#include "routes/face_routes.hpp"

#include "checkin/attendance_outbox.hpp"
#include "server/form.hpp"

namespace ostiarius::routes {

using lapilli::Json;
using server::Context;
using server::error_response;
using server::json_response;
using server::Response;

namespace {

/** 照合で確定した本人の出席を署名して送る。届かなければ outbox で再送する。 */
bool attend(const FaceRouteDeps& deps, const std::string& session_id, const face::IssuedSubject& subject) {
    attestation::SignableAttestation payload;
    payload.sub = subject.user_id;
    payload.placeId = deps.facility_id;
    payload.lanId = deps.lan_id;
    payload.nonce = session_id;
    payload.issuedAt = deps.db.now();
    payload.method = subject.method();
    payload.assurance = subject.assurance();
    payload.purpose = "attendance";
    return checkin::deliver_attestation(deps.db, deps.send_attendance, attestation::sign_attestation(payload, deps.private_key));
}

Response process_frame(const FaceRouteDeps& deps, Context& context) {
    if (!deps.authorization.is_authorized(context.request)) return error_response("kiosk_unauthorized", 401);
    const auto form = server::parse_form(context.request);
    const auto session_id = form.field("sessionId");
    const auto frame = form.file("frame");
    if (!session_id || !frame || frame->bytes.size() > kMaxFrameBytes) return error_response("bad_request", 400);
    try {
        const auto result = deps.flow.process(*session_id, frame->bytes);
        if (!result) return error_response("session_expired", 410);
        Json body = result->public_json();
        if (result->subject) body["attendance"] = Json{{"status", attend(deps, *session_id, *result->subject) ? "recorded" : "pending"}};
        return json_response(body);
    } catch (const std::runtime_error&) {
        // sidecar が止まっているか、応答が読めない。画面は顔認証を閉じて、ほかの手段を案内する。
        return error_response("face_disabled", 409);
    }
}

} // namespace

void add_face_routes(server::Router& router, std::string_view prefix, const FaceRouteDeps& deps) {
    router.post(std::string(prefix) + "/identity/face/frame", [deps](Context& context) { return process_frame(deps, context); });
}

} // namespace ostiarius::routes
