// Domain: mobile-checkin-fallback
#pragma once
// server/routes/mobile-checkin.ts の移植。passkey の無い来場者向けの画面と、低保証の互換経路。

#include <string>

#include "chain/screen_chains.hpp"
#include "checkin/login_checkin.hpp"
#include "checkin/passkey_checkin.hpp"
#include "server/router.hpp"

namespace ostiarius::routes {

struct MobileCheckinRouteDeps {
    std::string wifi_ssid;
    std::string wifi_password;
    /** 空ならパスワードの簡易フォームを出さない。 */
    std::string aedilis_base_url;
    /** 低保証の互換経路なので、明示的に有効にしたときだけ経路を足す (OSTIARIUS_LEGACY_METHODS)。 */
    bool session_checkin_enabled = false;
    bool password_checkin_enabled = false;
    checkin::LoginCheckinDeps login;
    checkin::AttendanceSender send_attendance;
    /** ctx の付いた `/checkin/session` を受けるチェーン。 */
    chain::ScreenChains* chains = nullptr;
};

/** 確認表示に要る学科・学年だけ。氏名は LAN へ流さない (spec/feature/lan-https-and-lan-url.md §8)。 */
lapilli::Json public_profile(const std::optional<checkin::VantanUserProfile>& profile);

void add_mobile_checkin_routes(server::Router& router, MobileCheckinRouteDeps deps);

} // namespace ostiarius::routes
