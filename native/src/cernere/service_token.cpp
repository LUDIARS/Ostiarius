#include "cernere/service_token.hpp"

#include <algorithm>
#include <exception>
#include <future>
#include <memory>
#include <optional>

#include "server/message.hpp"

namespace ostiarius::cernere {

namespace {

using lapilli::Json;

/** 期限ぎりぎりの token を配らないための猶予。 */
constexpr double kExpirySkewMs = 60'000;
/** expiresIn が欠けた応答を無期限にしない。 */
constexpr double kFallbackTtlMs = 5 * 60'000;

struct CachedToken {
    std::string token;
    double expires_at = 0;
};

class LoginTokens {
public:
    LoginTokens(ServiceTokenOptions options, server::Fetch fetch, server::Turn& turn, http_security::Clock now)
        : options_(std::move(options)), fetch_(std::move(fetch)), turn_(turn), now_(std::move(now)) {
        while (options_.cernere_base_url.ends_with('/')) options_.cernere_base_url.pop_back();
    }

    std::string get() {
        if (cached_ && cached_->expires_at > static_cast<double>(now_())) return cached_->token;
        if (in_flight_.valid()) {
            const auto login = in_flight_;
            const server::Turn::Release release(turn_);
            return login.get().token;
        }
        std::promise<CachedToken> result;
        in_flight_ = result.get_future().share();
        try {
            cached_ = login();
            in_flight_ = {};
            result.set_value(*cached_);
        } catch (...) {
            in_flight_ = {};
            result.set_exception(std::current_exception());
            throw;
        }
        return cached_->token;
    }

private:
    CachedToken login() const {
        portus::FetchRequest request;
        request.method = "POST";
        request.headers = {{"content-type", "application/json"}};
        request.body = lapilli::json::stringify(Json{{"grant_type", "project_credentials"},
                                                     {"client_id", options_.client_id},
                                                     {"client_secret", options_.client_secret}});
        const auto response = fetch_(options_.cernere_base_url + "/api/auth/login", request);
        if (!response.ok()) throw ServiceTokenError("cernere project login failed: HTTP " + std::to_string(response.status));
        const auto body = lapilli::json::try_parse(response.body);
        const auto token = server::string_field(body, "accessToken");
        if (!token || token->empty()) throw ServiceTokenError("cernere project login returned no accessToken");
        const auto* expires_in = server::field(body, "expiresIn");
        const double seconds = expires_in && expires_in->is_number() ? lapilli::json::js_number_value(*expires_in) : 0;
        const double ttl = seconds > 0 ? seconds * 1000 : kFallbackTtlMs;
        return {*token, static_cast<double>(now_()) + std::max(ttl - kExpirySkewMs, 0.0)};
    }

    ServiceTokenOptions options_;
    server::Fetch fetch_;
    server::Turn& turn_;
    http_security::Clock now_;
    std::optional<CachedToken> cached_;
    std::shared_future<CachedToken> in_flight_;
};

} // namespace

ServiceTokenProvider make_service_token_provider(ServiceTokenOptions options, server::Fetch fetch, server::Turn& turn,
                                                 http_security::Clock now) {
    return [tokens = std::make_shared<LoginTokens>(std::move(options), std::move(fetch), turn, std::move(now))] { return tokens->get(); };
}

ServiceTokenProvider static_service_token_provider(std::string token) {
    return [token = std::move(token)] { return token; };
}

} // namespace ostiarius::cernere
