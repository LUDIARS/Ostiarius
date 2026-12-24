// Domain: facility-location
#pragma once
// server/facility-location.ts の移植。会場位置の設定 (spec/feature/gps-location-statement.md §2)。
// OSTIARIUS_FACILITY_LAT / _LON (10 進度) / _RADIUS_M (正の整数 m)。3 値が揃って範囲内のときだけ返す。
// 欠けるか不正なら nullopt (位置の宣言を出さない)。不正値でも起動は止めず、警告だけ出す。

#include <cstdint>
#include <optional>

#include "config/env.hpp"

namespace ostiarius::config {

struct FacilityLocation {
    double lat = 0;
    double lon = 0;
    std::int64_t radiusM = 0;
    bool operator==(const FacilityLocation&) const = default;
};

std::optional<FacilityLocation> resolve_facility_location(const Env& env);

} // namespace ostiarius::config
