// Domain: cernere-integration
#pragma once
// server/cernere-attestation-submit.ts・onsite-mfa/cernere-submit.ts・venue-registration/cernere-submit.ts の移植。
// 署名済み attestation を Cernere の受け口へ直接送る (利用者端末を中継しない)。受け口ごとに決まった purpose だけを送る。

#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "cernere/service_token.hpp"

namespace ostiarius::cernere {

/** 受理なら nullopt、拒否なら固定語彙のコード (Cernere の拒否コードか kLocalSubmitErrorCodes)。 */
using SubmitError = std::optional<std::string>;
using AttestationSubmitter = std::function<SubmitError(const std::string& attestation)>;

/** Ostiarius 側で決まる送信失敗。Cernere の語彙と混ぜない。 */
std::span<const std::string_view> local_submit_error_codes() noexcept;
/** 現地確認 MFA の受け口の拒否コード。 */
std::span<const std::string_view> onsite_mfa_error_codes() noexcept;
/** 会場登録の受け口の拒否コード。 */
std::span<const std::string_view> venue_registration_error_codes() noexcept;
bool has_code(std::span<const std::string_view> codes, std::string_view code) noexcept;

struct SubmitOptions {
    std::string cernere_base_url;
    ServiceTokenProvider service_token;
    server::Fetch fetch;
};

/** purpose:"mfa" だけを送る。実行権を持って呼ぶ。 */
SubmitError submit_onsite_mfa_attestation(const SubmitOptions& options, const std::string& attestation);
/** purpose:"registration" だけを送る。実行権を持って呼ぶ。 */
SubmitError submit_venue_registration_attestation(const SubmitOptions& options, const std::string& attestation);

} // namespace ostiarius::cernere
