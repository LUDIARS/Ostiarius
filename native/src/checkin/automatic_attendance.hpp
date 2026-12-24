// Domain: attendance-delivery
#pragma once
// server/automatic-attendance.ts の移植。GLab が発行する短命な「この会場で出席する」証明を確かめる。

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "config/env.hpp"

namespace ostiarius::checkin {

struct FacilityChallenge {
    std::string sub;
    std::string nonce;
    double expires_at = 0;
};

/** `payload.signature` (HMAC-SHA256)。この会場宛てで、期限が 60 秒以内のものだけを受ける。 */
std::optional<FacilityChallenge> verify_facility_challenge(std::string_view raw, const std::string& secret, const std::string& facility_id,
                                                           const std::string& lan_id, std::int64_t now);

struct AutomaticAttendanceConfig {
    std::string secret;
    /** CORS で許可する GLab の origin。 */
    std::string origin;
    std::string interface_name;
};

/** 何も設定していなければ nullopt。半端な設定は std::runtime_error (起動しない)。 */
std::optional<AutomaticAttendanceConfig> automatic_attendance_config(const config::Env& env, bool is_tls);

} // namespace ostiarius::checkin
