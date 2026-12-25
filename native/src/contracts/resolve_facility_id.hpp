// Domain: gateway-bootstrap
#pragma once
// C-28 resolve_facility_id: 返すのは小文字の組織 UUID だけ。
#include "contracts/contract_runtime.hpp"

namespace ostiarius::contracts {
inline const auto resolve_facility_id_checks = augur::post_only([](const std::string& id, std::string_view) -> augur::Verdict {
    bool ok = id.size() == 36;
    for (std::size_t i = 0; ok && i < id.size(); ++i) {
        const char c = id[i];
        ok = (i == 8 || i == 13 || i == 18 || i == 23) ? c == '-' : ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'));
    }
    return ok ? augur::pass() : augur::fail("facilityId must be a lowercase organization UUID");
});
}
