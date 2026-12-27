// Domain: face-verification
#include "cernere/student_auth.hpp"

#include <string_view>

#include "server/message.hpp"

namespace ostiarius::cernere {

namespace {

using lapilli::Json;

constexpr std::string_view kLocalPrefix = "local:";
/** kiosk の登録セッションは最長 10 分。契約どおり 15 分の token だけを受ける。 */
constexpr int kTokenSeconds = 15 * 60;

} // namespace

std::optional<ResolvedStudent> StudentAuth::resolve(const std::optional<std::string>& code) const {
    if (!code) return std::nullopt;
    if (uses_cernere_) return code->empty() ? std::nullopt : exchange(*code);
    if (!code->starts_with(kLocalPrefix) || code->size() == kLocalPrefix.size()) return std::nullopt;
    return ResolvedStudent{code->substr(kLocalPrefix.size()), std::nullopt};
}

std::optional<ResolvedStudent> StudentAuth::exchange(const std::string& code) const {
    try {
        portus::FetchRequest request;
        request.timeout_ms = server::kScreenTimeoutMs;
        request.method = "POST";
        request.headers = {{"authorization", "Bearer " + service_token_()}, {"content-type", "application/json"}};
        request.body = lapilli::json::stringify(Json{{"code", code}});
        const auto response = fetch_(base_url_ + "/api/auth/code/exchange", request);
        const auto body = lapilli::json::try_parse(response.body);
        const auto user_id = server::string_field(body, "userId");
        const auto access_token = server::string_field(body, "accessToken");
        const auto* expires_in = server::field(body, "expiresIn");
        if (!response.ok() || !user_id || !access_token || !expires_in || *expires_in != Json(kTokenSeconds)) return std::nullopt;
        return ResolvedStudent{*user_id, *access_token};
    } catch (const std::runtime_error&) {
        return std::nullopt;
    }
}

} // namespace ostiarius::cernere
