// Domain: face-verification
#pragma once
// server/routes/identity-enroll.ts の移植。職員立会いの顔登録と、kiosk での登録の削除。
// 撮影フレームと写真はメモリ上でだけ扱い、ディスクへ書くのは封緘した後の値だけ。

#include <optional>
#include <string>

#include "cernere/consent_client.hpp"
#include "cernere/student_auth.hpp"
#include "chain/screen_chains.hpp"
#include "face/enrollment_session.hpp"
#include "face/local_key.hpp"
#include "face/sidecar_client.hpp"
#include "face/staff_session.hpp"
#include "server/router.hpp"
#include "store/db.hpp"

namespace ostiarius::routes {

/** 1 人の登録で撮る枚数。 */
inline constexpr int kEnrollShots = 6;

struct EnrollRouteDeps {
    store::Store& db;
    face::StaffSessionStore& staff;
    face::EnrollmentSessionStore& enrollment;
    const face::LocalFaceKeys& keys;
    face::SidecarClient sidecar;
    cernere::StudentAuth student_auth;
    cernere::ConsentClient consent;
    /** 同意の正本が Cernere か。false は Cernere を使わない検証・オフライン運用。 */
    bool uses_cernere_consent = true;
    std::string model_id;
    std::string facility_id;
    /** ctx の付いた要求を受けるチェーン。無ければ、一度に答えるだけ。 */
    chain::ScreenChains* chains = nullptr;
};

/** 生徒に示す同意の版と文面 (立会い登録と撮り直しで共通)。Cernere から取れなければ nullopt。 */
std::optional<cernere::ConsentPolicy> consent_policy(const cernere::ConsentClient& consent, bool uses_cernere_consent);
/** 版と文面が取れず、登録を始められないときの応答。 */
server::Response consent_policy_unavailable();
/** 登録を始めた応答の consent と shots (立会い登録と撮り直しで共通)。 */
lapilli::Json enroll_prompt_consent(const cernere::ConsentPolicy& policy);
lapilli::Json enroll_prompt_shots();
/** 生徒に示した版の同意を記録する。Cernere を使わない設定では、この PC だけの記録を作る。 */
cernere::ConsentAnswer record_consent(const EnrollRouteDeps& deps, const std::string& enroll_id, const std::optional<std::string>& student_access_token,
                                      const std::string& policy_version);
/** Cernere が受けた同意を、この登録とローカルの写しに残す。待つ間に登録が消えていれば偽 (写しも残さない)。 */
bool keep_consent(const EnrollRouteDeps& deps, const std::string& enroll_id, const std::string& student_user_id, const cernere::RecordedConsent& recorded);

/** deps の参照は router より長く生きること。 */
void add_enroll_routes(server::Router& router, const EnrollRouteDeps& deps);

} // namespace ostiarius::routes
