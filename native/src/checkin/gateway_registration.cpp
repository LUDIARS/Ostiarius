// Domain: aedilis-registration
#include "checkin/gateway_registration.hpp"


#include "lapilli/json.hpp"
#include "lapilli/text.hpp"

namespace ostiarius::checkin {

namespace {

constexpr std::size_t kLoggedReplyLength = 200;

std::string shorten(const std::string& text) {
    const auto units = lapilli::text::to_utf16(text);
    return lapilli::text::to_utf8(std::u16string_view(units).substr(0, kLoggedReplyLength));
}

} // namespace

bool register_gateway_key(const GatewayRegistration& registration, const RegistrationHooks& hooks) {
    const std::string url = registration.base_url + "/api/admin/gateways";
    portus::FetchRequest request;
    request.method = "POST";
    request.headers = {{"authorization", "Bearer " + registration.admin_token}, {"content-type", "application/json"}};
    request.body = lapilli::json::stringify(lapilli::Json{{"lanId", registration.lan_id},
                                                          {"publicKeyPem", registration.public_key_pem},
                                                          {"facilityId", registration.facility_id},
                                                          {"label", registration.label}});
    const std::string of_attempts = "/" + std::to_string(registration.max_attempts);
    for (int attempt = 1; attempt <= registration.max_attempts; ++attempt) {
        std::string failure;
        try {
            const auto response = hooks.fetch(url, request);
            const std::string status = "HTTP " + std::to_string(response.status);
            if (response.ok()) {
                hooks.log("[ostiarius] 公開鍵を Aedilis に自己登録: " + url + " lanId=" + registration.lan_id + " (" + status + ")");
                return true;
            }
            if (response.status >= 400 && response.status < 500) {
                hooks.log("[ostiarius] 自己登録が拒否されました (" + status + ") — 手動 provision に切替: " + shorten(response.body));
                return false;
            }
            failure = status;
        } catch (const portus::FetchError& error) {
            failure = error.what();
        }
        const bool is_last = attempt == registration.max_attempts;
        hooks.log("[ostiarius] 自己登録 失敗 (" + std::to_string(attempt) + of_attempts + "): " + failure +
                  (is_last ? std::string(" — 手動 provision にフォールバック") : " — " + std::to_string(hooks.retry_delay_ms) + "ms 後に再試行"));
        if (is_last || !hooks.wait()) return false;
    }
    return false;
}

} // namespace ostiarius::checkin
