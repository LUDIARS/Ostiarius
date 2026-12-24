// Domain: venue-registration
#pragma once
// server/venue-registration/issue.ts・nonce-ledger.ts の移植。会場 LAN から届いた nonce に、会場登録の attestation を発行して
// Cernere へ送る。本人確認はしない (新規登録者は顔も passkey もまだ持たない)。

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <unordered_map>

#include "attestation/attestation.hpp"
#include "cernere/attestation_submit.hpp"
#include "http_security/nonce.hpp"

namespace ostiarius::venue_registration {

/** 受け取った nonce の一回限りの台帳 (メモリ上)。Cernere の challenge の寿命 (5 分) より長く覚える。実行権を持って呼ぶ。 */
class NonceLedger {
public:
    explicit NonceLedger(http_security::Clock now = http_security::system_now_ms) : now_(std::move(now)) {}

    std::int64_t now() const { return now_(); }
    /** 初めての nonce なら記録して true。 */
    bool claim(const std::string& nonce);

private:
    http_security::Clock now_;
    std::unordered_map<std::string, std::int64_t> seen_at_;
};

inline constexpr std::string_view kNonceReused = "nonce_reused";

struct IssueDeps {
    NonceLedger& nonces;
    attestation::GatewayKey private_key;
    std::string lan_id;
    std::string facility_id;
    cernere::AttestationSubmitter submit;
};

/** 受理なら nullopt、断ったら kNonceReused か送信の拒否コード。 */
cernere::SubmitError issue_venue_registration(const IssueDeps& deps, const std::string& nonce);

} // namespace ostiarius::venue_registration
