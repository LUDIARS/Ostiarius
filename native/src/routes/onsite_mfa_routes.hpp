// Domain: onsite-mfa
#pragma once
// server/routes/onsite-mfa.ts・onsite-mfa-kiosk.ts の移植。現地確認 MFA の利用者端末向け API と kiosk 側の API。
// 端末からは nonce だけを受け、LAN の外からは受けない。kiosk の応答には照合した user id も nonce も載せない。

#include <string>

#include "checkin/passkey_checkin.hpp"
#include "face/verification_flow.hpp"
#include "kiosk/authorization.hpp"
#include "onsite_mfa/completion.hpp"
#include "server/router.hpp"

namespace ostiarius::routes {

inline constexpr std::string_view kOnsiteMfaApiPrefix = "/api/mfa/onsite/";

/** `/api/mfa/onsite/sessions` の下。CORS は App の LAN API の scope が付ける。 */
void add_onsite_mfa_routes(server::Router& router, onsite_mfa::SessionStore& sessions);

struct OnsiteMfaKioskDeps {
    kiosk::Authorization& authorization;
    face::FaceVerificationFlow& flow;
    /** 出席を送らないインスタンス。 */
    checkin::PasskeyCheckinService& passkey;
    onsite_mfa::CompletionDeps completion;
};

/** `/kiosk/mfa` の下。deps の参照は router より長く生きること。 */
void add_onsite_mfa_kiosk_routes(server::Router& router, const OnsiteMfaKioskDeps& deps);

} // namespace ostiarius::routes
