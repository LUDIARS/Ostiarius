// Domain: cocoiru-scoped-session
#pragma once
// server/routes/cocoiru-checkin.ts・cocoiru-native-session.ts の移植。Cocoiru の画面から、会場の LAN に居る利用者の出席の証明を出す。
// Cookie も共通 token も使わず、このサービスのセッション (Bearer) と、操作ごとの Cernere の許可だけで認める。

#include <functional>
#include <string>

#include "attestation/attestation.hpp"
#include "cocoiru/session_store.hpp"
#include "http_security/nonce.hpp"
#include "server/router.hpp"
#include "store/db.hpp"

namespace ostiarius::routes {

struct CocoiruRouteDeps {
    cocoiru::SessionStore& sessions;
    store::Store& db;
    http_security::ChallengeStore& challenges;
    attestation::GatewayKey private_key;
    std::string public_origin;
    std::string facility_id;
    std::string lan_id;
    std::function<bool(const server::Request&)> is_on_venue_lan;
};

/** `/checkin/cocoiru`・`/api/auth/native/exchange`・`/api/auth/native/logout`。deps の参照は router より長く生きること。 */
void add_cocoiru_routes(server::Router& router, const CocoiruRouteDeps& deps);

} // namespace ostiarius::routes
