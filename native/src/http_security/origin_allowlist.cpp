// Domain: lan-http-security
#include "http_security/origin_allowlist.hpp"

#include <algorithm>

#include "lapilli/url.hpp"
#include "contracts/contract_runtime.hpp" /* augur-inject:import:e473ae9e */
#include "../contracts/resolve_allowed_origin.hpp" /* augur-inject:contract-predicate:e1c7e242 */

namespace ostiarius::http_security {

std::optional<std::string> resolve_allowed_origin(std::optional<std::string_view> origin,
                                                  const std::vector<std::string>& allowlist) { return ::augur::invoke_observed(::augur::ContractSpec{"C-17", "9f1d291a", "src/http_security/origin_allowlist.cpp:11"}, ostiarius::contracts::resolve_allowed_origin_checks, [&]() -> std::optional<std::string> { /* augur-inject:contract-wrap:9f1d291a */
    if (!origin || origin->empty() || *origin == "*" || *origin == "null") return std::nullopt;
    if (std::find(allowlist.begin(), allowlist.end(), *origin) == allowlist.end()) return std::nullopt;
    return std::string(*origin);
}, origin, allowlist); /* augur-inject:contract-end:9f1d291a */ }

void assert_origin_allowlist(const std::vector<std::string>& origins) {
    for (const auto& origin : origins) {
        if (origin.find('*') != std::string::npos) throw OriginAllowlistError("CORS allowlist must not contain a wildcard");
        const auto parsed = lapilli::url::parse(origin);
        if (!parsed) throw OriginAllowlistError("CORS allowlist entry is not an origin: " + origin);
        if (parsed->origin() != origin) throw OriginAllowlistError("CORS allowlist entry must be a bare origin: " + origin);
    }
}

} // namespace ostiarius::http_security
