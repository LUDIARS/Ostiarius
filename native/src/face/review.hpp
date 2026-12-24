// Domain: face-verification
#pragma once
// server/face/review-service.ts・review-candidates.ts の移植。写真から作った pending テンプレートの職員審査。
// 承認は 2 通り: 撮り直して active を作る (reenroll、既定) か、写真由来の pending をそのまま使う (promote-photo)。
// 却下は理由が必須で、写真・pending・同意の写しを同時に消す。

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "cernere/service_token.hpp"
#include "face/enrollment_session.hpp"
#include "face/local_store.hpp"
#include "server/fetch.hpp"

namespace ostiarius::face {

enum class PromoteMode { reenroll, promote_photo };
std::string_view to_string(PromoteMode mode) noexcept;
std::optional<PromoteMode> promote_mode_from(std::string_view text) noexcept;

struct ReviewDeps {
    store::Store& db;
    const LocalFaceKeys& keys;
    EnrollmentSessionStore& enrollment;
    std::string model_id;
    std::string facility_id;
};

/** 失敗の理由 (応答の error)。成功なら空。 */
std::string_view approve_review(const ReviewDeps& deps, const std::string& user_id, PromoteMode mode, const std::string& staff_user_id,
                                const std::optional<std::string>& enroll_id);
/** reason は前後の空白を除いた 1〜256 文字。 */
std::string_view reject_review(const ReviewDeps& deps, const std::string& user_id, const std::string& reason, const std::string& staff_user_id);

struct ReviewCandidate {
    std::string user_id;
    /** 氏名は出さない。 */
    std::string hint;
    /** 写真から申請済みで審査待ち。false はまだ登録が無い生徒。 */
    bool is_pending = false;
    bool has_photo = false;
};

struct ReviewCandidateList {
    std::vector<ReviewCandidate> candidates;
    /** Cernere の名簿を引けたか。引けなくても審査待ちは出す。 */
    bool is_roster_available = true;
};

struct ReviewRoster {
    std::string cernere_base_url;
    cernere::ServiceTokenProvider service_token;
    std::string facility_id;
    /** 候補から外す職員の role。 */
    std::vector<std::string> staff_roles;
    server::Fetch fetch;
};

ReviewCandidateList list_review_candidates(store::Store& db, const ReviewRoster& roster);

} // namespace ostiarius::face
