// Domain: gateway-bootstrap
#pragma once
// server/facility-id.ts の移植。OSTIARIUS_FACILITY_ID は Cernere の組織 UUID でなければ起動時の設定エラー
// (spec/feature/venue-registration.md §4)。

#include <stdexcept>
#include <string>
#include <string_view>

namespace ostiarius::config {

class FacilityIdConfigError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

/** 前後の空白を除いた UUID を小文字で返す。UUID でなければ FacilityIdConfigError。 */
std::string resolve_facility_id(std::string_view value);

} // namespace ostiarius::config
