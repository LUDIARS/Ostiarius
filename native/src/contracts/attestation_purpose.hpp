// Domain: attestation-signing
#pragma once
// C-11 attestation_purpose: purpose が無ければ attendance、あればそのまま返す。
#include "contracts/contract_runtime.hpp"

namespace ostiarius::contracts {
inline const auto attestation_purpose_checks =
    augur::post_only([](const std::string& result, const std::optional<std::string>& purpose) -> augur::Verdict {
        if (!purpose) return result == "attendance" ? augur::pass() : augur::fail("a payload without purpose must read as attendance");
        return result == *purpose ? augur::pass() : augur::fail("an explicit purpose must be returned verbatim");
    });
}
