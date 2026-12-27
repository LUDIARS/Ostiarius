// Domain: venue-registration
#pragma once
// server/routes/venue-registration.ts の移植。会場ネットワーク限定の新規登録の利用者端末向け API。施設 LAN からだけ受ける。

#include <string_view>

#include "server/router.hpp"
#include "venue_registration/issue.hpp"

namespace ostiarius::routes {

inline constexpr std::string_view kVenueRegistrationApiPrefix = "/api/venue-registration/";

/** CORS は App の LAN API の scope が付ける。deps の参照は router より長く生きること。 */
void add_venue_registration_routes(server::Router& router, const venue_registration::IssueDeps& deps);

} // namespace ostiarius::routes
