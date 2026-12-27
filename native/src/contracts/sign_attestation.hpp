// Domain: attestation-signing
#pragma once
// C-10 sign_attestation: 鍵順固定の payload.signature。registration は sub=null・lan・network、
// attendance / mfa は sub があり network でない (contracts/sign-attestation.contract.ts と同じ)。
#include "contracts/contract_runtime.hpp"
#include "contracts/support.hpp"

namespace ostiarius::contracts {
inline const auto sign_attestation_checks = augur::post_only([](const std::string& token, const auto&, const auto&) -> augur::Verdict {
    const auto payload = support::compact_payload(token);
    if (!payload) return augur::fail("attestation must be payload.signature");
    if (!support::keys_in_order(*payload, support::kAttestationFieldOrder)) return augur::fail("payload keys must follow the fixed order");
    const auto purpose = support::string_or_empty(*payload, "purpose");
    if (purpose != "attendance" && purpose != "mfa" && purpose != "registration") {
        return augur::fail("purpose must be attendance, mfa or registration");
    }
    const auto method = support::string_or_empty(*payload, "method");
    const auto assurance = support::string_or_empty(*payload, "assurance");
    const auto& sub = payload->at("sub");
    if (purpose == "registration") {
        return sub.is_null() && method == "lan" && assurance == "network"
                   ? augur::pass()
                   : augur::fail("registration must carry sub=null, method=lan and assurance=network");
    }
    return sub.is_string() && !sub.get<std::string>().empty() && method != "lan" && assurance != "network"
               ? augur::pass()
               : augur::fail("attendance and mfa must carry a subject and a non-network assurance");
});
}
