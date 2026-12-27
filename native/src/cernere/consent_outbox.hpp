// Domain: face-verification
#pragma once
// server/face/consent-outbox.ts の移植。kiosk で登録を消したときの同意撤回を、Cernere へ届くまで再送する。
// ローカルの削除は先に終えておく (削除を Cernere の可用性に依存させない)。

#include <string_view>

#include "cernere/consent_client.hpp"
#include "store/db.hpp"

namespace ostiarius::cernere {

inline constexpr std::string_view kConsentRevokeTarget = "cernere:face-consent-revoke";

void enqueue_consent_revocation(store::Store& db, const RevokeConsentInput& input);

/** 期限の来た撤回を 1 回ずつ送り直す。読めない行は捨てる。 */
void retry_consent_revocations(store::Store& db, const ConsentClient& client);

} // namespace ostiarius::cernere
