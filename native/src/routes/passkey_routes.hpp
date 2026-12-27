// Domain: checkin-verification
#pragma once
// passkey の begin / finish を経路へつなぐ (server/passkey-checkin.ts の mountPasskeyCheckin と routes/checkin.ts、routes/identity.ts)。

#include <string>
#include <string_view>

#include "chain/screen_chains.hpp"
#include "checkin/passkey_checkin.hpp"
#include "kiosk/authorization.hpp"
#include "kiosk/identity_sessions.hpp"
#include "server/router.hpp"

namespace ostiarius::routes {

server::Response to_response(checkin::JsonResponse response);

/** 旧 `/checkin/begin`・`/checkin/finish` (セッションなし)。chains があれば、ctx の付いた finish をチェーンで受ける。 */
void add_checkin_routes(server::Router& router, checkin::PasskeyCheckinService& passkey, chain::ScreenChains* chains = nullptr);

struct IdentityRouteDeps {
    checkin::PasskeyCheckinService& passkey;
    kiosk::Authorization& authorization;
    kiosk::IdentitySessionStore& sessions;
    std::string cernere_frontend_url;
};

/** `<prefix>/identity/session`・`<prefix>/identity/passkey` の下。kiosk 画面は cookie の Path に収まる `/kiosk` の下を使う。
 *  deps の参照は router より長く生きること。 */
void add_identity_routes(server::Router& router, std::string_view prefix, const IdentityRouteDeps& deps);

} // namespace ostiarius::routes
