// Domain: face-verification
#include "routes/staff_routes.hpp"

#include <algorithm>

#include "checkin/attendance_outbox.hpp"
#include "face/local_store.hpp"
#include "face/verification_flow.hpp"
#include "http_security/lan_guard.hpp"
#include "lapilli/text.hpp"
#include "portus/id.hpp"
#include "routes/passkey_routes.hpp"
#include "server/app.hpp"
#include "server/request_target.hpp"

namespace ostiarius::routes {

using lapilli::Json;
using server::Context;
using server::error_response;
using server::json_response;
using server::Response;

namespace {

constexpr std::string_view kOverrideReasons[] = {"camera_down", "face_reject", "no_device", "other"};
constexpr std::int64_t kDayMs = 24 * 60 * 60 * 1000;

Response staff_unauthorized() { return error_response("staff_unauthorized", 401); }

/** 写真を端末と中継に残さない。 */
Response protect_photo(Response response) {
    response.set("cache-control", "private, no-store").set("referrer-policy", "no-referrer").set("x-content-type-options", "nosniff");
    return response;
}

bool has_staff_role(const StaffRouteDeps& deps, const std::string& user_id) {
    const auto roles = lapilli::json::try_parse(deps.db.credential_roles_of(user_id).value_or("[]"));
    if (!roles || !roles->is_array()) return false;
    return std::any_of(roles->begin(), roles->end(), [&](const Json& role) {
        return role.is_string() && std::find(deps.staff_roles.begin(), deps.staff_roles.end(), role.get<std::string>()) != deps.staff_roles.end();
    });
}

/** 確認した職員にだけ、特権操作用の短命な token を渡す。 */
Response finish_staff_login(const StaffRouteDeps& deps, Context& context) {
    const auto body = server::json_body(context.request);
    const auto verified = deps.passkey.verify_assertion(body);
    if (const auto* refused = std::get_if<checkin::JsonResponse>(&verified)) return to_response(*refused);
    const auto& user_id = std::get<checkin::VerifiedAssertion>(verified).user_id;
    deps.db.record_verification_issued("passkey", user_id, std::get<checkin::VerifiedAssertion>(verified).session_id);
    if (!has_staff_role(deps, user_id)) return error_response("staff_role_required", 403);
    return json_response(Json{{"ok", true}, {"staffSession", deps.sessions.create(user_id)}});
}

Response list_roster(const StaffRouteDeps& deps, Context& context) {
    if (!staff_actor(deps.sessions, context.request)) return staff_unauthorized();
    const auto wanted = lapilli::text::js_trim(server::query_value(context.query, "q").value_or(""));
    Json users = Json::array();
    for (const auto& user_id : deps.db.list_face_user_ids()) {
        if (user_id.find(wanted) != std::string::npos) users.push_back(Json{{"userId", user_id}, {"hint", face::subject_hint(user_id)}});
    }
    return json_response(Json{{"users", std::move(users)}});
}

Response show_photo(const StaffRouteDeps& deps, Context& context) {
    const auto actor = staff_actor(deps.sessions, context.request);
    if (!actor) return staff_unauthorized();
    if (!http_security::is_secure_lan(server::transport_facts(context.request))) return error_response("lan_only", 403);
    const auto& user_id = context.param("userId");
    const auto photo = face::read_face_photo(deps.db, deps.keys, user_id);
    if (!photo) return error_response("photo_not_found", 404);
    store::FaceEvent event;
    event.kind = "photo_view";
    event.outcome = "served";
    event.subjectUser = user_id;
    event.actorUser = *actor;
    deps.db.record_face_event(event);
    Response out;
    out.body.assign(photo->bytes.begin(), photo->bytes.end());
    return out.set("content-type", photo->contentType);
}

/** 職員が確かめて付ける出席。1 日の回数に上限を置く。 */
Response override_attendance(const StaffRouteDeps& deps, Context& context) {
    const auto actor = staff_actor(deps.sessions, context.request);
    if (!actor) return staff_unauthorized();
    const auto body = server::json_body(context.request);
    const auto user_id = server::string_field(body, "subjectUserId");
    const auto reason = server::string_field(body, "reasonCode");
    if (!user_id || !reason || std::find(std::begin(kOverrideReasons), std::end(kOverrideReasons), *reason) == std::end(kOverrideReasons)) {
        return error_response("bad_request", 400);
    }
    const std::int64_t now = deps.db.now();
    if (static_cast<double>(deps.db.count_staff_overrides_since(*actor, now - now % kDayMs)) >= deps.daily_override_limit) {
        return error_response("daily_override_limit", 429);
    }
    attestation::SignableAttestation payload;
    payload.sub = *user_id;
    payload.placeId = deps.facility_id;
    payload.lanId = deps.lan_id;
    payload.nonce = portus::uuidv4();
    payload.issuedAt = now;
    payload.method = "staff_override";
    payload.assurance = "manual";
    payload.purpose = "attendance";
    const bool is_recorded =
        checkin::deliver_attestation(deps.db, deps.send_attendance, attestation::sign_attestation(payload, deps.private_key));
    store::FaceEvent event;
    event.kind = "staff_override";
    event.outcome = "issued";
    event.method = "staff_override";
    event.subjectUser = *user_id;
    event.actorUser = *actor;
    event.reason = *reason;
    deps.db.record_face_event(event);
    return json_response(Json{{"ok", true}, {"method", "staff_override"}, {"attendance", Json{{"status", is_recorded ? "recorded" : "pending"}}}});
}

} // namespace

std::optional<std::string> staff_actor(face::StaffSessionStore& sessions, const server::Request& request) {
    return sessions.get(request.header("x-ostiarius-staff"));
}

void add_staff_routes(server::Router& router, const StaffRouteDeps& deps) {
    router.post("/identity/staff/begin", [deps](Context&) { return to_response(deps.passkey.begin()); });
    router.post("/identity/staff/finish", [deps](Context& context) { return finish_staff_login(deps, context); });
    router.get("/identity/staff/roster", [deps](Context& context) { return list_roster(deps, context); });
    router.get("/identity/face-photo/:userId", [deps](Context& context) { return protect_photo(show_photo(deps, context)); });
    router.post("/identity/admin/sync", [deps](Context& context) {
        if (!staff_actor(deps.sessions, context.request)) return staff_unauthorized();
        return json_response(Json{{"ok", true}, {"result", deps.sync_now()}}).set("cache-control", "no-store");
    });
    router.post("/identity/staff/override", [deps](Context& context) { return override_attendance(deps, context); });
}

} // namespace ostiarius::routes
