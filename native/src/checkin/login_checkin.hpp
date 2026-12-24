// Domain: mobile-checkin-fallback
#pragma once
// server/mobile-checkin.ts の移植。passkey の無い来場者向けに、Cernere のログイン (メール + パスワード) か
// 既存のセッション (accessToken) で本人を確かめ、低保証の attestation を発行する。
// OSTIARIUS_LEGACY_METHODS で明示したときだけ経路から届く。

#include <functional>
#include <optional>
#include <string>
#include <variant>

#include "attestation/attestation.hpp"
#include "http_security/nonce.hpp"
#include "server/fetch.hpp"
#include "store/db.hpp"

namespace ostiarius::checkin {

/** vantan_user のプロフィール (確認画面の表示用)。 */
struct VantanUserProfile {
    std::string department_name;
    double grade = 0;
    std::string name;
};
/** 未構成なら空の関数。失敗は例外で知らせてよい (チェックインは止めない)。 */
using ProfileLookup = std::function<std::optional<VantanUserProfile>(const std::string& user_id)>;

struct LoginCheckinDeps {
    /** 末尾スラッシュ無し。 */
    std::string cernere_base_url;
    std::string facility_id;
    std::string lan_id;
    http_security::ChallengeStore& challenges;
    attestation::GatewayKey private_key;
    ProfileLookup profile;
    store::Store& db;
    server::Fetch fetch;
    std::function<void(const std::string& line)> log;
    http_security::Clock now = http_security::system_now_ms;
};

struct LoginAttested {
    std::string access_token;
    std::string attestation;
    std::optional<VantanUserProfile> profile;
};
/** 利用者に見せる文言。どちらの資格情報が誤りかは漏らさない。 */
struct LoginRefused {
    std::string message;
};

std::variant<LoginAttested, LoginRefused> login_and_attest(const LoginCheckinDeps& deps, const std::string& email,
                                                           const std::string& password);
/** 保持済みの accessToken を `/api/auth/me` で確かめる。 */
std::variant<LoginAttested, LoginRefused> token_and_attest(const LoginCheckinDeps& deps, const std::string& access_token);

/** 会場 Wi-Fi の QR に載せる文字列 (`WIFI:S:<ssid>;T:WPA;P:<password>;;`、`\ ; , :` はエスケープ)。 */
std::string wifi_qr_payload(std::string_view ssid, std::string_view password);

} // namespace ostiarius::checkin
