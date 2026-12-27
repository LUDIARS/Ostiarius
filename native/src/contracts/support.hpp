// Domain: contract-observation
#pragma once
// 述語ヘッダが共有する小道具 (契約のモジュールではない)。

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "lapilli/crypto.hpp"
#include "lapilli/json.hpp"

namespace ostiarius::contracts::support {

/** `payload.signature` の payload を JSON として読む。形が違えば nullopt。 */
inline std::optional<lapilli::Json> compact_payload(std::string_view token) {
    const auto dot = token.find('.');
    if (dot == std::string_view::npos || dot == 0 || dot + 1 >= token.size()) return std::nullopt;
    const auto signature = token.substr(dot + 1);
    if (signature.find('.') != std::string_view::npos) return std::nullopt;
    const auto body = lapilli::crypto::base64url_decode(token.substr(0, dot));
    if (!body) return std::nullopt;
    try {
        auto parsed = lapilli::json::parse(*body);
        if (!parsed.is_object()) return std::nullopt;
        return parsed;
    } catch (...) {
        return std::nullopt;
    }
}

/** Object.keys(payload).join(',') === order.join(',') */
inline bool keys_in_order(const lapilli::Json& payload, const std::vector<std::string_view>& order) {
    if (payload.size() != order.size()) return false;
    std::size_t i = 0;
    for (const auto& item : payload.items()) {
        if (item.key() != order[i++]) return false;
    }
    return true;
}

inline const std::vector<std::string_view> kAttestationFieldOrder = {"sub", "placeId", "lanId", "nonce",
                                                                    "issuedAt", "method", "assurance", "purpose"};
inline const std::vector<std::string_view> kLocationFieldOrder = {"lanId", "facilityId", "lat", "lon",
                                                                 "radiusM", "issuedAt", "purpose"};

inline std::string string_or_empty(const lapilli::Json& payload, const char* key) {
    const auto it = payload.find(key);
    return it != payload.end() && it->is_string() ? it->get<std::string>() : std::string();
}

} // namespace ostiarius::contracts::support
