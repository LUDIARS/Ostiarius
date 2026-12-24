// Domain: facility-location
#pragma once
// C-22 sign_location_statement: 鍵順固定の payload.signature で purpose は location。
#include "contracts/contract_runtime.hpp"
#include "contracts/support.hpp"

namespace ostiarius::contracts {
inline const auto sign_location_statement_checks = augur::post_only([](const std::string& token, const auto&, const auto&) -> augur::Verdict {
    const auto payload = support::compact_payload(token);
    if (!payload) return augur::fail("statement must be payload.signature");
    if (!support::keys_in_order(*payload, support::kLocationFieldOrder)) return augur::fail("payload keys must follow the fixed order");
    return support::string_or_empty(*payload, "purpose") == "location" ? augur::pass() : augur::fail("purpose must be location");
});
}
