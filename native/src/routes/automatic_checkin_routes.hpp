// Domain: attendance-delivery
#pragma once
// server/routes/automatic-checkin.ts の移植。GLab の証明を持つ端末が会場の LAN に居るときだけ、出席の証明を返す。

#include <functional>
#include <string>

#include "attestation/attestation.hpp"
#include "checkin/automatic_attendance.hpp"
#include "http_security/nonce.hpp"
#include "server/router.hpp"

namespace ostiarius::routes {

struct AutomaticCheckinDeps {
    checkin::AutomaticAttendanceConfig config;
    std::string facility_id;
    std::string lan_id;
    attestation::GatewayKey private_key;
    std::function<bool(const server::Request&)> is_on_venue_lan;
    http_security::Clock now = http_security::system_now_ms;
};

void add_automatic_checkin_routes(server::Router& router, const AutomaticCheckinDeps& deps);

} // namespace ostiarius::routes
