// Domain: cernere-integration
#pragma once
// C-13・C-25 に共通: Cernere の受け口へ送ってよい attestation と、結果の語彙。
#include <algorithm>
#include <span>
#include <string>
#include <string_view>

#include "cernere/attestation_submit.hpp"
#include "contracts/contract_runtime.hpp"
#include "contracts/support.hpp"

namespace ostiarius::contracts::support {

/** 固定の 8 欄だけを持ち、purpose が受け口のもの。 */
inline augur::Verdict submittable(const std::string& attestation, std::string_view purpose) {
    const auto payload = compact_payload(attestation);
    if (!payload) return augur::fail("attestation must be payload.signature");
    if (!keys_in_order(*payload, kAttestationFieldOrder)) return augur::fail("payload must carry only the fixed attestation fields");
    return string_or_empty(*payload, "purpose") == purpose ? augur::pass() : augur::fail("only the purpose of the endpoint may be sent");
}

/** 受理 (nullopt) か、受け口の固定語彙・Ostiarius 側の送信失敗コード。 */
inline augur::Verdict fixed_vocabulary(const cernere::SubmitError& error, std::span<const std::string_view> codes) {
    if (!error || cernere::has_code(codes, *error) || cernere::has_code(cernere::local_submit_error_codes(), *error)) return augur::pass();
    return augur::fail("a rejection must use the fixed error vocabulary");
}

} // namespace ostiarius::contracts::support
