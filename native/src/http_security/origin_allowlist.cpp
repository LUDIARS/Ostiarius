#include "http_security/origin_allowlist.hpp"

#include <algorithm>

#include "lapilli/url.hpp"

namespace ostiarius::http_security {

std::optional<std::string> resolve_allowed_origin(std::optional<std::string_view> origin,
                                                  const std::vector<std::string>& allowlist) {
    if (!origin || origin->empty() || *origin == "*" || *origin == "null") return std::nullopt;
    if (std::find(allowlist.begin(), allowlist.end(), *origin) == allowlist.end()) return std::nullopt;
    return std::string(*origin);
}

void assert_origin_allowlist(const std::vector<std::string>& origins) {
    for (const auto& origin : origins) {
        if (origin.find('*') != std::string::npos) throw OriginAllowlistError("CORS allowlist must not contain a wildcard");
        const auto parsed = lapilli::url::parse(origin);
        if (!parsed) throw OriginAllowlistError("CORS allowlist entry is not an origin: " + origin);
        if (parsed->origin() != origin) throw OriginAllowlistError("CORS allowlist entry must be a bare origin: " + origin);
    }
}

} // namespace ostiarius::http_security
