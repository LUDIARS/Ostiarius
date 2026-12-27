// Domain: onsite-mfa
#pragma once
// C-14 complete_onsite_mfa(deps, session_id, identity): 1 回だけ送り、送った後は submitted か rejected になる。passkey は medium を超えない。
#include "contracts/contract_runtime.hpp"

namespace ostiarius::contracts {
inline const auto complete_onsite_mfa_checks = augur::predicates(
    [](const auto&, const auto&, const auto& identity) -> augur::Verdict {
        if (identity.method == "passkey" && identity.assurance != "medium") return augur::fail("a kiosk passkey is medium assurance");
        return augur::pass();
    },
    [](const auto& view, const auto&, const auto&, const auto&) -> augur::Verdict {
        if (!view || view->state == "submitted" || view->state == "rejected") return augur::pass();
        return augur::fail("a completed session must be submitted or rejected");
    });
}
