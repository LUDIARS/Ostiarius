// Domain: gateway-bootstrap
#include "config/facility_id.hpp"

#include "lapilli/text.hpp"
#include "contracts/contract_runtime.hpp" /* augur-inject:import:3e831bf1 */
#include "../contracts/resolve_facility_id.hpp" /* augur-inject:contract-predicate:a9a1235b */

namespace ostiarius::config {

namespace {

bool is_hex(char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }

// TS: /^[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}$/i
bool is_uuid(std::string_view s) {
    if (s.size() != 36) return false;
    for (std::size_t i = 0; i < s.size(); ++i) {
        const bool dash = i == 8 || i == 13 || i == 18 || i == 23;
        if (dash ? s[i] != '-' : !is_hex(s[i])) return false;
    }
    return true;
}

} // namespace

std::string resolve_facility_id(std::string_view value) { return ::augur::invoke_observed(::augur::ContractSpec{"C-28", "98b05564", "src/config/facility_id.cpp:24"}, ostiarius::contracts::resolve_facility_id_checks, [&]() -> std::string { /* augur-inject:contract-wrap:98b05564 */
    std::string trimmed = lapilli::text::js_trim(value);
    if (!is_uuid(trimmed)) {
        throw FacilityIdConfigError(
            "OSTIARIUS_FACILITY_ID は Cernere の組織 UUID (organizations.id) を指定してください。"
            " UUID でない施設 ID (例: glab-main) では顔の同意記録と会場登録が Cernere に拒否されます。");
    }
    for (char& c : trimmed)
        if (c >= 'A' && c <= 'F') c = static_cast<char>(c - 'A' + 'a');
    return trimmed;
}, value); /* augur-inject:contract-end:98b05564 */ }

} // namespace ostiarius::config
