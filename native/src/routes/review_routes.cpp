// Domain: face-verification
#include "routes/review_routes.hpp"

#include "http_security/lan_guard.hpp"
#include "lapilli/text.hpp"
#include "routes/enroll_chains.hpp"
#include "routes/enroll_routes.hpp"
#include "routes/staff_routes.hpp"
#include "server/app.hpp"

namespace ostiarius::routes {

using lapilli::Json;
using server::Context;
using server::error_response;
using server::json_response;
using server::Response;

namespace {

constexpr std::size_t kMaxReasonLength = 256;

Response list_candidates(const ReviewRouteDeps& deps, Context& context) {
    if (!staff_actor(deps.staff, context.request)) return error_response("staff_unauthorized", 401);
    const auto found = face::list_review_candidates(deps.review.db, deps.roster);
    Json candidates = Json::array();
    for (const auto& candidate : found.candidates) {
        candidates.push_back(Json{{"userId", candidate.user_id},
                                  {"hint", candidate.hint},
                                  {"state", candidate.is_pending ? "pending" : "unregistered"},
                                  {"hasPhoto", candidate.has_photo}});
    }
    return json_response(Json{{"candidates", std::move(candidates)}, {"rosterAvailable", found.is_roster_available}}).set("cache-control", "no-store");
}

/** 撮り直しも同意の記録を伴うので、生徒本人の authCode を求める。 */
Response start_reenroll(const ReviewRouteDeps& deps, Context& context) {
    const auto actor = staff_actor(deps.staff, context.request);
    const auto body = server::json_body(context.request);
    if (deps.chains && chain::ScreenChains::is_chain_request(body)) return deps.chains->start(kReenrollStartOperation, context.request.body, actor);
    if (!actor) return error_response("staff_unauthorized", 401);
    const auto user_id = server::string_field(body, "userId");
    if (!user_id || user_id->empty()) return error_response("bad_request", 400);
    const auto policy = consent_policy(deps.consent, deps.uses_cernere_consent);
    if (!policy) return consent_policy_unavailable();
    const auto student = deps.student_auth.resolve(server::string_field(body, "studentAuthCode"));
    if (!student) return error_response("student_auth_failed", 401);
    if (student->user_id != *user_id) return error_response("student_mismatch", 409);
    const auto id = deps.review.enrollment.start(*user_id, *actor, student->access_token, policy->version);
    return json_response(Json{{"enrollId", id}, {"consent", enroll_prompt_consent(*policy)}, {"shots", enroll_prompt_shots()}});
}

/** 承認・却下に共通の検査。通れば職員の user id。 */
std::variant<std::string, Response> require_lan_staff(const ReviewRouteDeps& deps, const server::Request& request) {
    const auto actor = staff_actor(deps.staff, request);
    if (!actor) return error_response("staff_unauthorized", 401);
    if (!http_security::is_secure_lan(server::transport_facts(request))) return error_response("lan_only", 403);
    return *actor;
}

Response review_failure(std::string_view failure) { return error_response(failure, failure == "pending_not_found" ? 404 : 409); }

Response approve(const ReviewRouteDeps& deps, Context& context) {
    const auto actor = require_lan_staff(deps, context.request);
    if (const auto* refused = std::get_if<Response>(&actor)) return *refused;
    const auto body = server::json_body(context.request);
    const auto user_id = server::string_field(body, "userId");
    const auto mode = face::promote_mode_from(server::string_field(body, "mode").value_or("reenroll"));
    if (!user_id || user_id->empty() || !mode) return error_response("bad_request", 400);
    const auto failure = face::approve_review(deps.review, *user_id, *mode, std::get<std::string>(actor), server::string_field(body, "enrollId"));
    if (!failure.empty()) return review_failure(failure);
    return json_response(Json{{"ok", true}, {"mode", face::to_string(*mode)}});
}

Response reject(const ReviewRouteDeps& deps, Context& context) {
    const auto actor = require_lan_staff(deps, context.request);
    if (const auto* refused = std::get_if<Response>(&actor)) return *refused;
    const auto body = server::json_body(context.request);
    const auto user_id = server::string_field(body, "userId");
    if (!user_id || user_id->empty()) return error_response("bad_request", 400);
    // 理由の無い却下は、何も消す前に止める。
    const auto reason = lapilli::text::js_trim(server::string_field(body, "reason").value_or(""));
    if (reason.empty()) return error_response("reason_required", 400);
    if (lapilli::text::js_length(reason) > kMaxReasonLength) return error_response("reason_too_long", 400);
    const auto failure = face::reject_review(deps.review, *user_id, reason, std::get<std::string>(actor));
    return failure.empty() ? json_response(Json{{"ok", true}}) : review_failure(failure);
}

} // namespace

void add_review_routes(server::Router& router, const ReviewRouteDeps& deps) {
    router.get("/identity/review/candidates", [deps](Context& context) { return list_candidates(deps, context); });
    router.post("/identity/review/reenroll/start", [deps](Context& context) { return start_reenroll(deps, context); });
    router.post("/identity/review/approve", [deps](Context& context) { return approve(deps, context); });
    router.post("/identity/review/reject", [deps](Context& context) { return reject(deps, context); });
}

} // namespace ostiarius::routes
