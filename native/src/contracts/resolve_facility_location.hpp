// Domain: facility-location
#pragma once
// C-23 resolve_facility_location: 3 値のどれかが空なら null。返すなら緯度経度は範囲内、半径は正の整数。
#include <cmath>

#include "contracts/contract_runtime.hpp"
#include "lapilli/text.hpp"

namespace ostiarius::contracts {
inline const auto resolve_facility_location_checks = augur::post_only([](const auto& location, const auto& env) -> augur::Verdict {
    for (const char* key : {"OSTIARIUS_FACILITY_LAT", "OSTIARIUS_FACILITY_LON", "OSTIARIUS_FACILITY_RADIUS_M"}) {
        const auto value = env(key);
        if (!value || lapilli::text::js_trim(*value).empty()) {
            return location ? augur::fail("a missing value must disable the statement") : augur::pass();
        }
    }
    if (!location) return augur::pass();
    if (!(location->lat >= -90 && location->lat <= 90)) return augur::fail("lat must be within -90..90");
    if (!(location->lon >= -180 && location->lon <= 180)) return augur::fail("lon must be within -180..180");
    return location->radiusM > 0 ? augur::pass() : augur::fail("radiusM must be a positive integer");
});
}
