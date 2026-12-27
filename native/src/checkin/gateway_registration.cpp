// Domain: aedilis-registration
#include "checkin/gateway_registration.hpp"

#include <algorithm>

#include "lapilli/json.hpp"
#include "lapilli/text.hpp"
#include "server/message.hpp"

namespace ostiarius::checkin {

namespace {

constexpr std::size_t kLoggedReplyLength = 200;

std::string shorten(const std::string& text) {
    const auto units = lapilli::text::to_utf16(text);
    return lapilli::text::to_utf8(std::u16string_view(units).substr(0, kLoggedReplyLength));
}

/** 同じ場所・同じ鍵で登録が済んでいるか。Aedilis は登録し直すたびに gateway token を替えるので、要らない登録をしない。 */
bool is_registered(const GatewayRegistration& registration, const std::string& body) {
    const auto parsed = lapilli::json::try_parse(body);
    const auto* items = server::field(parsed, "items");
    if (!items || !items->is_array()) return false;
    const auto same = [](const lapilli::Json& item, const char* key, const std::string& expected) {
        const auto it = item.find(key);
        return it != item.end() && it->is_string() && lapilli::text::js_trim(it->get_ref<const std::string&>()) == lapilli::text::js_trim(expected);
    };
    return std::any_of(items->begin(), items->end(), [&](const lapilli::Json& item) {
        return item.is_object() && same(item, "lan_id", registration.lan_id) && same(item, "facility_id", registration.facility_id) &&
               same(item, "public_key_pem", registration.public_key_pem);
    });
}

} // namespace

bool register_gateway_key(const GatewayRegistration& registration, const RegistrationHooks& hooks) {
    const std::string url = registration.base_url + "/api/admin/gateways";
    portus::FetchRequest lookup;
    lookup.timeout_ms = server::kSyncTimeoutMs;
    lookup.headers = {{"authorization", "Bearer " + registration.admin_token}};
    portus::FetchRequest request;
    request.timeout_ms = server::kSyncTimeoutMs;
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
            auto response = hooks.fetch(url, lookup);
            if (response.ok() && is_registered(registration, response.body)) {
                hooks.log("[ostiarius] 公開鍵は Aedilis に登録済みです: " + url + " lanId=" + registration.lan_id);
                return true;
            }
            // 一覧の口を持たない Aedilis には、そのまま登録する。
            if (response.ok() || response.status == 404 || response.status == 405) {
                response = hooks.fetch(url, request);
                if (response.ok()) {
                    hooks.log("[ostiarius] 公開鍵を Aedilis に自己登録: " + url + " lanId=" + registration.lan_id + " (HTTP " +
                              std::to_string(response.status) + ")");
                    hooks.log("[ostiarius] gateway token が新しくなりました。AEDILIS_GATEWAY_TOKEN に前の値を入れている場合は、管理者が発行し直して設定してください");
                    return true;
                }
            }
            const std::string status = "HTTP " + std::to_string(response.status);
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
