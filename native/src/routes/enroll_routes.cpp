// Domain: face-verification
#include "routes/enroll_routes.hpp"

#include <algorithm>
#include <variant>

#include "cernere/consent_outbox.hpp"
#include "face/local_store.hpp"
#include "face/verification_flow.hpp"
#include "http_security/lan_guard.hpp"
#include "routes/enroll_chains.hpp"
#include "routes/face_routes.hpp"
#include "routes/staff_routes.hpp"
#include "server/app.hpp"
#include "server/form.hpp"

namespace ostiarius::routes {

using lapilli::Json;
using server::Context;
using server::error_response;
using server::json_response;
using server::Response;

namespace {

constexpr std::size_t kMaxPhotoBytes = 2'000'000;
constexpr std::string_view kPhotoTypes[] = {"image/jpeg", "image/png", "image/webp"};

/** 始めた職員本人の登録だけを扱う。 */
struct OwnedEnrollment {
    std::string actor;
    std::string id;
    face::Enrollment* session = nullptr;
};

std::variant<OwnedEnrollment, Response> find_owned(const EnrollRouteDeps& deps, const std::string& actor, const std::string& id) {
    auto* session = deps.enrollment.get(id);
    if (!session) return error_response("enroll_expired", 410);
    if (session->staff_user_id != actor) return error_response("enrollment_forbidden", 403);
    return OwnedEnrollment{actor, id, session};
}

void record_event(store::Store& db, const char* kind, const char* outcome, std::optional<std::string> method, const std::string& subject,
                  const std::string& actor, std::optional<std::string> reason) {
    store::FaceEvent event;
    event.kind = kind;
    event.outcome = outcome;
    event.method = std::move(method);
    event.subjectUser = subject;
    event.actorUser = actor;
    event.reason = std::move(reason);
    db.record_face_event(event);
}

face::StoreTemplateInput template_input(const EnrollRouteDeps& deps, const OwnedEnrollment& owned, std::vector<float> embedding,
                                        double quality, store::FaceTemplateState state) {
    face::StoreTemplateInput input;
    input.userId = owned.session->student_user_id;
    input.facilityId = deps.facility_id;
    input.embedding = std::move(embedding);
    input.modelId = deps.model_id;
    input.quality = quality;
    input.state = state;
    input.consentId = owned.session->consent_id;
    input.enrolledBy = owned.actor;
    return input;
}

/** ctx の付いた要求なら、チェーンとして受けて答える。 */
std::optional<Response> start_as_chain(const EnrollRouteDeps& deps, std::uint16_t operation, const Context& context) {
    if (!deps.chains || !chain::ScreenChains::is_chain_request(server::json_body(context.request))) return std::nullopt;
    return deps.chains->start(operation, context.request.body, staff_actor(deps.staff, context.request));
}

Response start(const EnrollRouteDeps& deps, Context& context) {
    if (auto answer = start_as_chain(deps, kEnrollStartOperation, context)) return std::move(*answer);
    const auto actor = staff_actor(deps.staff, context.request);
    if (!actor) return error_response("staff_unauthorized", 401);
    // 認証コードは 1 回しか使えないので、先に同意文を取る。
    const auto policy = consent_policy(deps.consent, deps.uses_cernere_consent);
    if (!policy) return consent_policy_unavailable();
    const auto student = deps.student_auth.resolve(server::string_field(server::json_body(context.request), "studentAuthCode"));
    if (!student) return error_response("student_auth_failed", 401);
    const auto id = deps.enrollment.start(student->user_id, *actor, student->access_token, policy->version);
    return json_response(Json{{"enrollId", id},
                              {"student", Json{{"userId", student->user_id}, {"hint", face::subject_hint(student->user_id)}}},
                              {"consent", enroll_prompt_consent(*policy)},
                              {"shots", enroll_prompt_shots()}});
}

Response consent(const EnrollRouteDeps& deps, Context& context) {
    if (auto answer = start_as_chain(deps, kEnrollConsentOperation, context)) return std::move(*answer);
    const auto body = server::json_body(context.request);
    const auto id = server::string_field(body, "enrollId");
    const auto* accepted = server::field(body, "accepted");
    if (!id || !accepted || *accepted != Json(true)) return error_response("consent_required", 409);
    const auto actor = staff_actor(deps.staff, context.request);
    if (!actor) return error_response("staff_unauthorized", 401);
    const auto owned = find_owned(deps, *actor, *id);
    if (const auto* refused = std::get_if<Response>(&owned)) return *refused;
    // Cernere を待つ間に登録が消えることがあるので、要る値は先に写す。
    const auto* session = std::get<OwnedEnrollment>(owned).session;
    const std::string student_user_id = session->student_user_id;
    const std::string policy_version = session->consent_policy_version;
    const auto access_token = session->student_access_token;
    const auto [recorded, failure] = record_consent(deps, *id, access_token, policy_version);
    if (failure == cernere::ConsentFailure::policy_outdated) {
        // 示した文面が古くなったので、この登録では同意を取り直せない。始めからやり直してもらう。
        deps.enrollment.cancel(*id);
        return error_response("consent_policy_changed", 409);
    }
    if (!recorded || !keep_consent(deps, *id, student_user_id, *recorded)) return error_response("consent_record_failed", 503);
    return json_response(Json{{"ok", true}, {"policyVersion", recorded->policy_version}});
}

Response add_frame(const EnrollRouteDeps& deps, Context& context) {
    const auto actor = staff_actor(deps.staff, context.request);
    if (!actor) return error_response("staff_unauthorized", 401);
    const auto form = server::parse_form(context.request);
    const auto id = form.field("enrollId");
    const auto frame = form.file("frame");
    if (!id || !frame || frame->bytes.size() > kMaxFrameBytes) return error_response("bad_request", 400);
    const auto owned = find_owned(deps, *actor, *id);
    if (const auto* refused = std::get_if<Response>(&owned)) return *refused;
    const auto extracted = deps.sidecar.embed(frame->bytes);
    const bool is_accepted = deps.enrollment.add(*id, extracted.embedding, extracted.passes_quality ? 1 : 0);
    const auto* session = deps.enrollment.get(*id);
    return json_response(Json{{"accepted", is_accepted},
                              {"hint", is_accepted ? "accepted" : "hold_still"},
                              {"shotsDone", session ? session->embeddings.size() : 0},
                              {"shotsRequired", kEnrollShots}});
}

/** 写真 1 枚から pending のテンプレートを作る。特徴量を取り出せない写真は何も保存しない。 */
Response add_photo(const EnrollRouteDeps& deps, Context& context) {
    const auto actor = staff_actor(deps.staff, context.request);
    if (!actor) return error_response("staff_unauthorized", 401);
    if (!http_security::is_secure_lan(server::transport_facts(context.request))) return error_response("lan_only", 403);
    const auto form = server::parse_form(context.request);
    const auto id = form.field("enrollId");
    const auto photo = form.file("photo");
    if (!id || !photo) return error_response("bad_request", 400);
    if (photo->bytes.size() > kMaxPhotoBytes ||
        std::find(std::begin(kPhotoTypes), std::end(kPhotoTypes), photo->content_type) == std::end(kPhotoTypes)) {
        return error_response("unsupported_photo", 415);
    }
    const auto found = find_owned(deps, *actor, *id);
    if (const auto* refused = std::get_if<Response>(&found)) return *refused;
    // sidecar を待つ間に登録が消えることがあるので写しを持つ。
    face::Enrollment session = *std::get<OwnedEnrollment>(found).session;
    if (!session.consent_id) return error_response("consent_required", 409);
    const auto extracted = deps.sidecar.embed(photo->bytes);
    auto embedding = face::decode_face_embedding(extracted.embedding);
    if (!embedding) return error_response("no_face_in_photo", 422);
    const OwnedEnrollment owned{*actor, *id, &session};
    const auto version = face::store_face_template(
        deps.db, deps.keys,
        template_input(deps, owned, std::move(*embedding), extracted.passes_quality ? 1 : 0, store::FaceTemplateState::pending));
    face::StorePhotoInput stored;
    stored.userId = session.student_user_id;
    stored.facilityId = deps.facility_id;
    stored.bytes.assign(photo->bytes.begin(), photo->bytes.end());
    stored.contentType = photo->content_type;
    stored.consentId = session.consent_id;
    face::store_face_photo(deps.db, deps.keys, stored);
    record_event(deps.db, "enroll", "pending", "photo", session.student_user_id, *actor, std::nullopt);
    return json_response(Json{{"ok", true}, {"state", "pending"}, {"version", version}});
}

/** 職員が実機で撮った登録は審査済みとして active で保存する。 */
Response commit(const EnrollRouteDeps& deps, Context& context) {
    const auto id = server::string_field(server::json_body(context.request), "enrollId");
    if (!id) return error_response("bad_request", 400);
    const auto actor = staff_actor(deps.staff, context.request);
    if (!actor) return error_response("staff_unauthorized", 401);
    const auto found = find_owned(deps, *actor, *id);
    if (const auto* refused = std::get_if<Response>(&found)) return *refused;
    const auto& owned = std::get<OwnedEnrollment>(found);
    if (!owned.session->consent_id) return error_response("consent_required", 409);
    auto embedding = face::average_embedding(owned.session->embeddings);
    if (!embedding) return error_response("insufficient_shots", 409);
    const auto version = face::store_face_template(
        deps.db, deps.keys,
        template_input(deps, owned, std::move(*embedding), owned.session->average_quality(), store::FaceTemplateState::active));
    record_event(deps.db, "enroll", "issued", std::nullopt, owned.session->student_user_id, *actor,
                 "shots:" + std::to_string(owned.session->embeddings.size()));
    deps.enrollment.cancel(*id);
    return json_response(Json{{"ok", true}, {"version", version}});
}

/** 本人の削除 (職員立会い)。ローカルを先に消し、Cernere への撤回は outbox で届くまで送る。 */
Response remove_registration(const EnrollRouteDeps& deps, Context& context) {
    const auto actor = staff_actor(deps.staff, context.request);
    if (!actor) return error_response("staff_unauthorized", 401);
    if (!http_security::is_secure_lan(server::transport_facts(context.request))) return error_response("lan_only", 403);
    const auto& user_id = context.param("userId");
    const auto removed = face::delete_face_registration(deps.db, user_id);
    if (removed == store::FaceSubjectRowCounts{}) return error_response("registration_not_found", 404);
    cernere::enqueue_consent_revocation(deps.db, {user_id, *actor});
    record_event(deps.db, "registration_delete", "deleted", std::nullopt, user_id, *actor, "kiosk_self_delete");
    return json_response(Json{
        {"ok", true}, {"removed", Json{{"templates", removed.templates}, {"photos", removed.photos}, {"consents", removed.consents}}}});
}

Response cancel(const EnrollRouteDeps& deps, Context& context) {
    const auto actor = staff_actor(deps.staff, context.request);
    if (!actor) return error_response("staff_unauthorized", 401);
    const auto& id = context.param("enrollId");
    const auto found = find_owned(deps, *actor, id);
    if (const auto* refused = std::get_if<Response>(&found)) return *refused;
    deps.enrollment.cancel(id);
    return json_response(Json{{"ok", true}});
}

} // namespace

cernere::ConsentAnswer record_consent(const EnrollRouteDeps& deps, const std::string& enroll_id, const std::optional<std::string>& student_access_token,
                                      const std::string& policy_version) {
    if (!deps.uses_cernere_consent) return {cernere::RecordedConsent{"local:" + enroll_id, policy_version, deps.db.now()}};
    if (!student_access_token || student_access_token->empty()) return {std::nullopt, cernere::ConsentFailure::refused};
    return deps.consent.record_consent(*student_access_token, policy_version);
}

bool keep_consent(const EnrollRouteDeps& deps, const std::string& enroll_id, const std::string& student_user_id, const cernere::RecordedConsent& recorded) {
    if (!deps.enrollment.consent(enroll_id, recorded.consent_id)) return false;
    // 写しをローカルにも残す (Cernere 不通でも期限を判定できるように)。
    store::FaceConsentCopyRecord copy;
    copy.userId = student_user_id;
    copy.consentId = recorded.consent_id;
    copy.policyVersion = recorded.policy_version;
    copy.at = recorded.at;
    face::store_face_consent_copy(deps.db, copy);
    return true;
}

std::optional<cernere::ConsentPolicy> consent_policy(const cernere::ConsentClient& consent, bool uses_cernere_consent) {
    if (uses_cernere_consent) return consent.fetch_policy();
    return cernere::ConsentPolicy{std::string(face::kFaceConsentPolicyVersion), std::string(face::kFaceConsentText)};
}

Response consent_policy_unavailable() { return error_response("consent_policy_unavailable", 503); }

Json enroll_prompt_consent(const cernere::ConsentPolicy& policy) { return Json{{"policyVersion", policy.version}, {"text", policy.text}}; }

Json enroll_prompt_shots() { return Json{{"required", kEnrollShots}}; }

void add_enroll_routes(server::Router& router, const EnrollRouteDeps& deps) {
    router.post("/identity/enroll/start", [deps](Context& context) { return start(deps, context); });
    router.post("/identity/enroll/consent", [deps](Context& context) { return consent(deps, context); });
    router.post("/identity/enroll/frame", [deps](Context& context) { return add_frame(deps, context); });
    router.post("/identity/enroll/photo", [deps](Context& context) { return add_photo(deps, context); });
    router.post("/identity/enroll/commit", [deps](Context& context) { return commit(deps, context); });
    router.add("DELETE", "/identity/enroll/registration/:userId", [deps](Context& context) { return remove_registration(deps, context); });
    router.add("DELETE", "/identity/enroll/:enrollId", [deps](Context& context) { return cancel(deps, context); });
}

} // namespace ostiarius::routes
