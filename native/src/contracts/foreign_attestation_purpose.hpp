// Domain: attestation-signing
#pragma once
// C-27 foreign_attestation_purpose: 返すのは既知の purpose で、期待した purpose 自身は返さない。
#include "contracts/contract_runtime.hpp"

namespace ostiarius::contracts {
inline const auto foreign_attestation_purpose_checks = augur::post_only(
    [](const std::optional<std::string>& foreign, std::string_view, std::string_view expected) -> augur::Verdict {
        if (!foreign) return augur::pass();
        if (*foreign != "attendance" && *foreign != "mfa" && *foreign != "location" && *foreign != "registration") {
            return augur::fail("a foreign purpose must be a known purpose");
        }
        return *foreign != expected ? augur::pass() : augur::fail("the expected purpose must not be reported as foreign");
    });
}
