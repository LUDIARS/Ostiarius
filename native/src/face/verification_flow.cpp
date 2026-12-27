// Domain: face-verification
#include "face/verification_flow.hpp"

#include <random>

#include "lapilli/text.hpp"

namespace ostiarius::face {

using kiosk::IdentityState;
using lapilli::Json;

namespace {

constexpr int kSpoofLimit = 3;
constexpr int kAmbiguousLimit = 10;
constexpr std::int64_t kChallengeMs = 8'000;

double system_random() {
    static std::random_device source;
    return std::generate_canonical<double, 32>(source);
}

} // namespace

std::string subject_hint(std::string_view user_id) { return "ID / " + lapilli::text::js_slice(user_id, -2); }

Json FaceFrameResult::public_json() const {
    return Json{{"state", kiosk::to_string(state)},
                {"hint", hint ? Json(*hint) : Json(nullptr)},
                {"challenge", challenge ? Json{{"kind", to_string(challenge->kind)}, {"deadline", challenge->deadline}} : Json(nullptr)},
                {"result", subject ? Json{{"subjectHint", subject_hint(subject->user_id)}, {"assurance", subject->assurance()}} : Json(nullptr)}};
}

FaceVerificationFlow::FaceVerificationFlow(store::Store& db, kiosk::IdentitySessionStore& sessions, SidecarClient sidecar,
                                           std::function<FaceRoster()> roster, FaceFlowOptions options, std::function<double()> random)
    : db_(db), sessions_(sessions), sidecar_(std::move(sidecar)), roster_(std::move(roster)), options_(options),
      random_(random ? std::move(random) : system_random) {}

std::shared_ptr<FaceVerificationFlow::FlowState> FaceVerificationFlow::flow_of(const std::string& session_id) {
    if (const auto it = flows_.find(session_id); it != flows_.end()) return it->second;
    // 期限切れのセッションの進み具合は残さない。
    std::erase_if(flows_, [this](const auto& entry) { return sessions_.get(entry.first) == nullptr; });
    return flows_.emplace(session_id, std::make_shared<FlowState>()).first->second;
}

std::optional<FaceFrameResult> FaceVerificationFlow::process(const std::string& session_id, std::string_view frame) {
    const auto* session = sessions_.get(session_id);
    if (!session || session->state == IdentityState::issued || session->state == IdentityState::fallback) return std::nullopt;
    sessions_.touch(session_id);
    const auto flow = flow_of(session_id);
    const auto face = sidecar_.analyze(frame, flow->challenge ? "embedding,liveness,blendshapes" : "embedding,liveness");
    if (!face) return scanning(session_id, "no_face");
    if (!face->passes_quality) return scanning(session_id, face->quality_hint.value_or("hold_still"));
    if (face->liveness < options_.liveness_threshold) {
        return ++flow->spoof >= kSpoofLimit ? fallback(session_id, "spoof_retry") : scanning(session_id, "spoof_retry");
    }
    const auto embedding = decode_face_embedding(face->embedding);
    if (!embedding) return scanning(session_id, "hold_still");
    const auto match = find_face_match(*embedding, roster_());
    if (flow->challenge) return continue_challenge(session_id, *flow, match, face->signals);
    if (!match || match->score < options_.match_threshold) return scanning(session_id, "no_match");
    if (match->score - match->runnerUp < options_.margin) {
        return ++flow->ambiguous >= kAmbiguousLimit ? fallback(session_id, "ambiguous") : scanning(session_id, "ambiguous");
    }
    const auto user_id = flow->vote.add(match, options_.match_threshold, options_.margin);
    if (!user_id) return scanning(session_id, std::nullopt);
    if (!options_.requires_challenge) return issued(session_id, {*user_id, false});
    return start_challenge(session_id, *flow, *user_id);
}

FaceFrameResult FaceVerificationFlow::start_challenge(const std::string& session_id, FlowState& flow, const std::string& user_id) {
    flow.challenge = PendingChallenge{{challenge_from(random_()), db_.now() + kChallengeMs}, false, user_id};
    sessions_.transition(session_id, IdentityState::challenging);
    FaceFrameResult out;
    out.state = IdentityState::challenging;
    out.challenge = flow.challenge->prompt;
    return out;
}

FaceFrameResult FaceVerificationFlow::continue_challenge(const std::string& session_id, FlowState& flow, const std::optional<FaceMatch>& match,
                                                         const FaceSignals& signals) {
    auto& challenge = *flow.challenge;
    if (db_.now() > challenge.prompt.deadline || !match || match->userId != challenge.user_id) return fallback(session_id, "challenge_failed");
    challenge.moved = has_moved(challenge.prompt.kind, challenge.moved, signals);
    if (is_challenge_complete(challenge.prompt.kind, challenge.moved, signals)) return issued(session_id, {challenge.user_id, true});
    FaceFrameResult out;
    out.state = IdentityState::challenging;
    out.challenge = challenge.prompt;
    return out;
}

FaceFrameResult FaceVerificationFlow::scanning(const std::string& session_id, std::optional<std::string> hint) {
    sessions_.transition(session_id, IdentityState::scanning);
    FaceFrameResult out;
    out.hint = std::move(hint);
    return out;
}

FaceFrameResult FaceVerificationFlow::fallback(const std::string& session_id, const std::string& reason) {
    sessions_.transition(session_id, IdentityState::fallback);
    store::FaceEvent event;
    event.outcome = reason;
    event.sessionId = session_id;
    db_.record_face_event(event);
    FaceFrameResult out;
    out.state = IdentityState::fallback;
    out.hint = reason;
    return out;
}

FaceFrameResult FaceVerificationFlow::issued(const std::string& session_id, IssuedSubject subject) {
    const std::string method(subject.method());
    sessions_.transition(session_id, IdentityState::issued, method);
    store::FaceEvent event;
    event.outcome = "issued";
    event.method = method;
    event.subjectUser = subject.user_id;
    event.sessionId = session_id;
    db_.record_face_event(event);
    FaceFrameResult out;
    out.state = IdentityState::issued;
    out.subject = std::move(subject);
    return out;
}

} // namespace ostiarius::face
