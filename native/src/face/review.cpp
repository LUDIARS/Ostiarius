// Domain: face-verification
#include "face/review.hpp"

#include <algorithm>
#include <set>

#include "face/verification_flow.hpp"
#include "portus/url.hpp"
#include "server/message.hpp"
#include "server/url_encode.hpp"

namespace ostiarius::face {

namespace {

using lapilli::Json;

constexpr std::size_t kCandidateLimit = 200;

void record_review(store::Store& db, const char* outcome, std::optional<std::string> method, const std::string& user_id,
                   const std::string& staff_user_id, const std::string& reason) {
    store::FaceEvent event;
    event.kind = "photo_review";
    event.outcome = outcome;
    event.method = std::move(method);
    event.subjectUser = user_id;
    event.actorUser = staff_user_id;
    event.reason = reason;
    db.record_face_event(event);
}

/** 撮り直したショットを active で保存する。失敗の理由を返す。 */
std::string_view store_reenrolled(const ReviewDeps& deps, const std::string& user_id, const std::string& staff_user_id,
                                  const std::optional<std::string>& enroll_id) {
    const auto* session = enroll_id && !enroll_id->empty() ? deps.enrollment.get(*enroll_id) : nullptr;
    if (!session || session->student_user_id != user_id || !session->consent_id) return "enrollment_required";
    auto embedding = average_embedding(session->embeddings);
    if (!embedding) return "insufficient_shots";
    StoreTemplateInput input;
    input.userId = user_id;
    input.facilityId = deps.facility_id;
    input.embedding = std::move(*embedding);
    input.modelId = deps.model_id;
    input.quality = session->average_quality();
    input.state = store::FaceTemplateState::active;
    input.consentId = session->consent_id;
    input.enrolledBy = staff_user_id;
    store_face_template(deps.db, deps.keys, input);
    deps.enrollment.cancel(*enroll_id);
    return {};
}

std::string candidate_hint(const std::string& user_id, const std::optional<std::string>& hint) {
    return hint && !hint->empty() ? *hint : subject_hint(user_id);
}

/** 名簿の利用者 (object だけ)。引けなければ例外。 */
std::vector<Json> roster_users(const ReviewRoster& roster) {
    portus::Url base;
    if (!portus::parse_url(roster.cernere_base_url, base)) throw std::runtime_error("Invalid URL");
    portus::FetchRequest request;
    request.timeout_ms = server::kScreenTimeoutMs;
    request.headers = {{"authorization", "Bearer " + roster.service_token()}};
    const auto response = roster.fetch(base.origin() + "/api/identity/roster?facilityId=" + server::encode_uri_component(roster.facility_id), request);
    if (!response.ok()) throw std::runtime_error("roster failed: HTTP " + std::to_string(response.status));
    const auto body = lapilli::json::try_parse(response.body);
    if (!body || body->is_null()) throw std::runtime_error("roster failed: 応答が JSON ではありません");
    std::vector<Json> out;
    const auto* users = server::field(body, "users");
    if (!users || !users->is_array()) return out;
    for (const auto& user : *users) {
        if (user.is_object()) out.push_back(user);
    }
    return out;
}

bool has_any_role(const Json& user, const std::vector<std::string>& wanted) {
    const auto* roles = server::field(user, "roles");
    if (!roles || !roles->is_array()) return false;
    return std::any_of(roles->begin(), roles->end(), [&](const Json& role) {
        return role.is_string() && std::find(wanted.begin(), wanted.end(), role.get<std::string>()) != wanted.end();
    });
}

} // namespace

std::string_view to_string(PromoteMode mode) noexcept { return mode == PromoteMode::reenroll ? "reenroll" : "promote-photo"; }

std::optional<PromoteMode> promote_mode_from(std::string_view text) noexcept {
    if (text == "reenroll") return PromoteMode::reenroll;
    if (text == "promote-photo") return PromoteMode::promote_photo;
    return std::nullopt;
}

std::string_view approve_review(const ReviewDeps& deps, const std::string& user_id, PromoteMode mode, const std::string& staff_user_id,
                                const std::optional<std::string>& enroll_id) {
    if (mode == PromoteMode::reenroll) {
        if (const auto failure = store_reenrolled(deps, user_id, staff_user_id, enroll_id); !failure.empty()) return failure;
    } else if (!activate_face_template(deps.db, user_id)) {
        return "pending_not_found";
    }
    const std::string name(to_string(mode));
    record_review(deps.db, "approved", name, user_id, staff_user_id, name);
    return {};
}

std::string_view reject_review(const ReviewDeps& deps, const std::string& user_id, const std::string& reason, const std::string& staff_user_id) {
    const auto removed = delete_face_registration(deps.db, user_id);
    if (removed.templates == 0 && removed.photos == 0) return "pending_not_found";
    record_review(deps.db, "rejected", std::nullopt, user_id, staff_user_id, reason);
    return {};
}

ReviewCandidateList list_review_candidates(store::Store& db, const ReviewRoster& roster) {
    ReviewCandidateList out;
    const auto photo_owners = db.list_face_photo_user_ids();
    const std::set<std::string> with_photo(photo_owners.begin(), photo_owners.end());
    for (const auto& row : db.list_face_templates(store::FaceTemplateState::pending)) {
        out.candidates.push_back({row.user_id, subject_hint(row.user_id), true, with_photo.contains(row.user_id)});
    }
    std::set<std::string> enrolled;
    for (const auto& row : db.list_face_templates()) enrolled.insert(row.user_id);
    try {
        for (const auto& user : roster_users(roster)) {
            if (out.candidates.size() >= kCandidateLimit) break;
            const auto user_id = server::string_field(user, "userId");
            if (!user_id || user_id->empty() || enrolled.contains(*user_id) || has_any_role(user, roster.staff_roles)) continue;
            out.candidates.push_back({*user_id, candidate_hint(*user_id, server::string_field(user, "hint")), false, false});
        }
    } catch (const std::runtime_error&) {
        out.is_roster_available = false;
    }
    return out;
}

} // namespace ostiarius::face
