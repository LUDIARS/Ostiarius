// Domain: checkin-verification
#pragma once
// server/routes/kiosk.ts と kiosk-proximity.ts の移植。kiosk 画面・出席用 QR・スマホを近づけて使うパスキー。

#include <set>
#include <string>

#include "checkin/passkey_checkin.hpp"
#include "kiosk/authorization.hpp"
#include "kiosk/identity_sessions.hpp"
#include "server/router.hpp"

namespace ostiarius::routes {

/** 参照は router より長く生きること。 */
struct KioskRouteDeps {
    kiosk::Authorization& authorization;
    kiosk::IdentitySessionStore& sessions;
    std::string pwa_origin;
};
void add_kiosk_routes(server::Router& router, const KioskRouteDeps& deps);

struct ProximityRouteDeps {
    kiosk::Authorization& authorization;
    kiosk::IdentitySessionStore& sessions;
    /** 出席専用の challenge を持つ service (Cernere の MFA の完了には使えない)。 */
    checkin::PasskeyCheckinService& passkey;
    std::string pwa_origin;
    std::string rp_id;
};
/** 処理中のセッション (同じセッションの二重操作を断る)。router より長く生きること。 */
using BusySessions = std::set<std::string>;
void add_proximity_routes(server::Router& router, const ProximityRouteDeps& deps, BusySessions& busy);

/** スマホを近づける方式を出してよい origin か。端末側の対応は実機で確かめる必要がある (server/proximity-capability.ts)。 */
bool proximity_origin_allowed(bool is_tls, std::string_view host, std::string_view expected_origin, std::string_view rp_id);

} // namespace ostiarius::routes
