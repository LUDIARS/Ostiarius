// Domain: onsite-mfa
#pragma once
// server/onsite-mfa/completion.ts の移植。kiosk で本人が確定した後に purpose:"mfa" で署名し、Cernere へだけ送る。
// 出席 (Aedilis) へは送らない (MFA 用の attestation を出席に流用させない)。

#include <optional>
#include <string>

#include "attestation/attestation.hpp"
#include "cernere/attestation_submit.hpp"
#include "onsite_mfa/session_store.hpp"

namespace ostiarius::onsite_mfa {

/** kiosk の照合で確定した本人。顔画像・テンプレート・スコアは持たない。 */
struct Identity {
    std::string sub;
    /** face | face_passive | passkey */
    std::string method;
    /** high | medium */
    std::string assurance;
};

struct CompletionDeps {
    SessionStore& sessions;
    attestation::GatewayKey private_key;
    std::string lan_id;
    std::string facility_id;
    cernere::AttestationSubmitter submit;
};

/** 確認待ちでないセッション (期限切れ・送信済み・不明) なら nullopt。 */
std::optional<View> complete_onsite_mfa(const CompletionDeps& deps, const std::string& session_id, const Identity& identity);

} // namespace ostiarius::onsite_mfa
