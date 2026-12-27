// Domain: lan-http-security
#pragma once
// C-17 resolve_allowed_origin: `*` は返さない。返すのは許可リストに完全一致した Origin そのものだけ。
#include <algorithm>

#include "contracts/contract_runtime.hpp"

namespace ostiarius::contracts {
inline const auto resolve_allowed_origin_checks =
    augur::post_only([](const std::optional<std::string>& result, const auto& origin, const auto& allowlist) -> augur::Verdict {
        if (result && *result == "*") return augur::fail("a wildcard origin must never be allowed");
        const auto listed = [&](std::string_view value) { return std::find(allowlist.begin(), allowlist.end(), value) != allowlist.end(); };
        const bool allowable = origin && !origin->empty() && *origin != "*" && *origin != "null" && listed(*origin);
        if (!result) return allowable ? augur::fail("an allow-listed origin was rejected") : augur::pass();
        return origin && *result == *origin && listed(*result) ? augur::pass() : augur::fail("only an exact allow-listed origin may be echoed");
    });
}
