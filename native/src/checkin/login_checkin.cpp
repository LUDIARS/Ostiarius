// Domain: mobile-checkin-fallback
#include "checkin/login_checkin.hpp"

#include "lapilli/crypto.hpp"
#include "lapilli/json.hpp"
#include "server/message.hpp"

namespace ostiarius::checkin {

namespace {

using lapilli::Json;

constexpr const char* kUnreachable = "ログインサーバーに接続できませんでした。しばらくしてから再度お試しください。";
constexpr const char* kBadCredentials = "メールアドレスまたはパスワードが正しくありません。";
constexpr const char* kRetired = "メールアドレスとパスワードでのチェックインは終了しました。受付の端末でパスキーを使ってチェックインしてください。";
constexpr const char* kBadSession = "セッションが無効です。もう一度ログインしてください。";
constexpr const char* kMfaAccount =
    "このアカウントは多要素認証 (MFA) が有効なため、この簡易チェックインでは利用できません。PC のパスキーチェックインをご利用ください。";

void log(const LoginCheckinDeps& deps, const std::string& line) {
    if (deps.log) deps.log("[ostiarius] " + line);
}

LoginAttested attest(const LoginCheckinDeps& deps, const std::string& user_id, std::string access_token, const char* method) {
    LoginAttested out;
    out.access_token = std::move(access_token);
    out.attestation = issue_low_attestation(deps, user_id, method);
    return out;
}

} // namespace

std::optional<VantanUserProfile> find_profile(const LoginCheckinDeps& deps, const std::string& user_id, const char* what) {
    if (!deps.profile) return std::nullopt;
    try {
        return deps.profile(user_id);
    } catch (const std::exception& error) {
        log(deps, std::string(what) + ": vantan_user profile 取得失敗 (継続): " + error.what());
        return std::nullopt;
    }
}

std::string issue_low_attestation(const LoginCheckinDeps& deps, const std::string& user_id, const char* method) {
    attestation::SignableAttestation payload;
    payload.sub = user_id;
    payload.placeId = deps.facility_id;
    payload.lanId = deps.lan_id;
    payload.nonce = lapilli::crypto::base64url_encode(lapilli::crypto::random_bytes(32));
    payload.issuedAt = deps.now();
    payload.method = method;
    payload.assurance = "low";
    payload.purpose = "attendance";
    deps.challenges.put(payload.nonce);
    auto token = attestation::sign_attestation(payload, deps.private_key);
    deps.db.record_verification_issued(method, user_id, std::nullopt);
    return token;
}

std::variant<LoginAttested, LoginRefused> login_and_attest(const LoginCheckinDeps& deps, const std::string& email,
                                                           const std::string& password) {
    portus::FetchRequest request;
    request.timeout_ms = server::kScreenTimeoutMs;
    request.method = "POST";
    request.headers = {{"content-type", "application/json"}};
    request.body = lapilli::json::stringify(Json{{"email", email}, {"password", password}});
    portus::FetchResponse response;
    try {
        response = deps.fetch(deps.cernere_base_url + "/api/auth/login", request);
    } catch (const portus::FetchError& error) {
        log(deps, std::string("mobile-checkin login 失敗 (Cernere 不通): ") + error.what());
        return LoginRefused{kUnreachable};
    }
    if (response.status == 410) return LoginRefused{kRetired};
    if (!response.ok()) return LoginRefused{kBadCredentials};
    const auto body = lapilli::json::try_parse(response.body);
    if (const auto* mfa = server::field(body, "mfaRequired"); mfa && *mfa == Json(true)) return LoginRefused{kMfaAccount};
    const auto* user = server::field(body, "user");
    const auto user_id = user ? server::string_field(*user, "id") : std::nullopt;
    const auto access_token = server::string_field(body, "accessToken");
    if (!user_id || user_id->empty() || !access_token || access_token->empty()) {
        log(deps, "mobile-checkin login: Cernere response が想定形状と異なる");
        return LoginRefused{kBadCredentials};
    }
    auto out = attest(deps, *user_id, *access_token, "password");
    out.profile = find_profile(deps, *user_id, "mobile-checkin");
    log(deps, "mobile check-in verified user=" + *user_id + " → attestation issued");
    return out;
}

std::variant<std::string, IdentityRefused> identify_by_token(const LoginCheckinDeps& deps, const std::string& access_token) {
    portus::FetchRequest request;
    request.timeout_ms = server::kScreenTimeoutMs;
    request.headers = {{"authorization", "Bearer " + access_token}};
    portus::FetchResponse response;
    try {
        response = deps.fetch(deps.cernere_base_url + "/api/auth/me", request);
    } catch (const portus::FetchError& error) {
        log(deps, std::string("session check-in 失敗 (Cernere 不通): ") + error.what());
        return IdentityRefused{kUnreachable, true};
    }
    if (!response.ok()) return IdentityRefused{kBadSession, response.status >= 500};
    auto user_id = server::string_field(lapilli::json::try_parse(response.body), "id");
    if (!user_id || user_id->empty()) {
        log(deps, "session check-in: /api/auth/me response が想定形状と異なる");
        return IdentityRefused{kBadSession, true};
    }
    return std::move(*user_id);
}

std::variant<LoginAttested, LoginRefused> token_and_attest(const LoginCheckinDeps& deps, const std::string& access_token) {
    const auto identified = identify_by_token(deps, access_token);
    if (const auto* refused = std::get_if<IdentityRefused>(&identified)) return LoginRefused{refused->message};
    const auto& user_id = std::get<std::string>(identified);
    auto out = attest(deps, user_id, access_token, "session");
    out.profile = find_profile(deps, user_id, "session check-in");
    log(deps, "session check-in verified user=" + user_id + " → attestation issued");
    return out;
}

std::string wifi_qr_payload(std::string_view ssid, std::string_view password) {
    const auto escape = [](std::string_view value) {
        std::string out;
        for (const char c : value) {
            if (c == '\\' || c == ';' || c == ',' || c == ':') out.push_back('\\');
            out.push_back(c);
        }
        return out;
    };
    return "WIFI:S:" + escape(ssid) + ";T:WPA;P:" + escape(password) + ";;";
}

} // namespace ostiarius::checkin
