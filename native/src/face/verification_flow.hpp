// Domain: face-verification
#pragma once
// server/face/verification-flow.ts の移植。kiosk の 1 フレームごとに、照合 → 3 回連続の一致 → 動作の指示、と進めて本人を確定する。

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>

#include "face/local_store.hpp"
#include "face/sidecar_client.hpp"
#include "kiosk/identity_sessions.hpp"
#include "lapilli/json.hpp"

namespace ostiarius::face {

struct ChallengePrompt {
    ChallengeKind kind = ChallengeKind::blink;
    std::int64_t deadline = 0;
};

/** 確定した本人。user_id は kiosk の応答に載せない。 */
struct IssuedSubject {
    std::string user_id;
    /** 動作の指示まで通れば high (face)、指示なしの設定なら medium (face_passive)。 */
    bool is_high_assurance = false;

    std::string_view method() const noexcept { return is_high_assurance ? "face" : "face_passive"; }
    std::string_view assurance() const noexcept { return is_high_assurance ? "high" : "medium"; }
};

struct FaceFrameResult {
    kiosk::IdentityState state = kiosk::IdentityState::scanning;
    std::optional<std::string> hint;
    std::optional<ChallengePrompt> challenge;
    /** issued のときだけ。 */
    std::optional<IssuedSubject> subject;

    /** kiosk の画面へ返す形。照合した user id は末尾 2 文字の hint だけにする。 */
    lapilli::Json public_json() const;
};

/** 氏名の代わりに出す弱い識別 (`ID / <末尾 2 文字>`)。 */
std::string subject_hint(std::string_view user_id);

struct FaceFlowOptions {
    double match_threshold = 0;
    double margin = 0;
    double liveness_threshold = 0;
    bool requires_challenge = true;
};

/** 実行権を持って呼ぶ。 */
class FaceVerificationFlow {
public:
    /** random は 0 以上 1 未満。 */
    FaceVerificationFlow(store::Store& db, kiosk::IdentitySessionStore& sessions, SidecarClient sidecar, std::function<FaceRoster()> roster,
                         FaceFlowOptions options, std::function<double()> random = {});

    /** セッションが無いか終わっていれば nullopt。sidecar が使えなければ例外。 */
    std::optional<FaceFrameResult> process(const std::string& session_id, std::string_view frame);

private:
    struct PendingChallenge {
        ChallengePrompt prompt;
        bool moved = false;
        std::string user_id;
    };
    struct FlowState {
        ConsecutiveFaceVote vote;
        int spoof = 0;
        int ambiguous = 0;
        std::optional<PendingChallenge> challenge;
    };

    std::shared_ptr<FlowState> flow_of(const std::string& session_id);
    FaceFrameResult continue_challenge(const std::string& session_id, FlowState& flow, const std::optional<FaceMatch>& match,
                                       const FaceSignals& signals);
    FaceFrameResult start_challenge(const std::string& session_id, FlowState& flow, const std::string& user_id);
    FaceFrameResult scanning(const std::string& session_id, std::optional<std::string> hint);
    FaceFrameResult fallback(const std::string& session_id, const std::string& reason);
    FaceFrameResult issued(const std::string& session_id, IssuedSubject subject);

    store::Store& db_;
    kiosk::IdentitySessionStore& sessions_;
    SidecarClient sidecar_;
    std::function<FaceRoster()> roster_;
    FaceFlowOptions options_;
    std::function<double()> random_;
    std::unordered_map<std::string, std::shared_ptr<FlowState>> flows_;
};

} // namespace ostiarius::face
