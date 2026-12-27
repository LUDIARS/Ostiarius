// Domain: cocoiru-scoped-session
#include "cernere/composite.hpp"

#include <algorithm>
#include <chrono>

#include "lapilli/crypto.hpp"
#include "portus/id.hpp"
#include "portus/url.hpp"
#include "server/message.hpp"

namespace ostiarius::cernere {

namespace {

using lapilli::Json;

constexpr int kExchangeTimeoutMs = 15'000;
constexpr int kAuthorityTimeoutMs = 10'000;
constexpr int kPermitSeconds = 30;
constexpr std::string_view kRisk = "important";

portus::FetchRequest json_request(const Json& body, int timeout_ms) {
    portus::FetchRequest request;
    request.method = "POST";
    request.headers = {{"content-type", "application/json"}};
    request.body = lapilli::json::stringify(body);
    request.timeout_ms = timeout_ms;
    return request;
}

Json read_json(const portus::FetchResponse& response) {
    auto body = lapilli::json::try_parse(response.body);
    if (!body) throw CompositeError("Cernere の応答が JSON ではありません");
    return std::move(*body);
}

std::string authority_origin(const std::string& url_text) {
    portus::Url url;
    const bool is_origin = portus::parse_url(url_text, url) && url.userinfo.empty() && url.target == "/" && url_text.find('#') == std::string::npos;
    const bool is_loopback = url.host == "localhost" || url.host == "127.0.0.1" || url.host == "::1";
    if (!is_origin || !(url.scheme == "https" || (url.scheme == "http" && is_loopback))) {
        throw CompositeError("Cernere authority must be an HTTPS or loopback HTTP origin");
    }
    return url.origin();
}

/** 利用者の欄が揃っていれば返す (email は文字列か null)。 */
std::optional<CompositeUser> read_user(const Json& value) {
    const auto* user = server::field(value, "user");
    if (!user) return std::nullopt;
    const auto id = server::string_field(*user, "id");
    const auto role = server::string_field(*user, "role");
    const auto* email = server::field(*user, "email");
    if (!id || !role || !server::string_field(*user, "displayName") || !email || !(email->is_null() || email->is_string())) return std::nullopt;
    return CompositeUser{*id, *role};
}

bool is_opaque_token(std::string_view text) {
    return text.size() == 43 && std::all_of(text.begin(), text.end(), [](char c) {
        return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
    });
}

/** 固定幅の 10 進数を読み、text を進める。 */
std::optional<int> take_digits(std::string_view& text, std::size_t count) {
    if (text.size() < count) return std::nullopt;
    int value = 0;
    for (std::size_t i = 0; i < count; ++i) {
        if (text[i] < '0' || text[i] > '9') return std::nullopt;
        value = value * 10 + (text[i] - '0');
    }
    text.remove_prefix(count);
    return value;
}

bool take_char(std::string_view& text, char wanted) {
    if (text.empty() || text.front() != wanted) return false;
    text.remove_prefix(1);
    return true;
}

/** `Z` か `±hh:mm`。UTC との差 (分)。 */
std::optional<int> take_offset_minutes(std::string_view& text) {
    if (take_char(text, 'Z')) return 0;
    const bool is_negative = !text.empty() && text.front() == '-';
    if (!take_char(text, '+') && !take_char(text, '-')) return std::nullopt;
    const auto hours = take_digits(text, 2);
    if (!hours || !take_char(text, ':')) return std::nullopt;
    const auto minutes = take_digits(text, 2);
    if (!minutes || *hours > 23 || *minutes > 59) return std::nullopt;
    return (is_negative ? -1 : 1) * (*hours * 60 + *minutes);
}

} // namespace

std::string sha256_base64url(std::string_view text) { return lapilli::crypto::base64url_encode(lapilli::crypto::sha256_raw(text)); }

std::optional<std::int64_t> parse_iso_time(std::string_view text) {
    using namespace std::chrono;
    const auto year_value = take_digits(text, 4);
    if (!year_value || !take_char(text, '-')) return std::nullopt;
    const auto month_value = take_digits(text, 2);
    if (!month_value || !take_char(text, '-')) return std::nullopt;
    const auto day_value = take_digits(text, 2);
    if (!day_value || !take_char(text, 'T')) return std::nullopt;
    const auto hour_value = take_digits(text, 2);
    if (!hour_value || !take_char(text, ':')) return std::nullopt;
    const auto minute_value = take_digits(text, 2);
    if (!minute_value) return std::nullopt;
    int second_value = 0;
    int milliseconds_value = 0;
    if (take_char(text, ':')) {
        const auto parsed = take_digits(text, 2);
        if (!parsed) return std::nullopt;
        second_value = *parsed;
        if (take_char(text, '.')) {
            int scale = 100;
            if (text.empty() || text.front() < '0' || text.front() > '9') return std::nullopt;
            while (const auto digit = take_digits(text, 1)) {
                milliseconds_value += *digit * scale;
                scale /= 10;
            }
        }
    }
    const auto offset = take_offset_minutes(text);
    if (!offset || !text.empty()) return std::nullopt;
    const year_month_day date{year(*year_value), month(static_cast<unsigned>(*month_value)), day(static_cast<unsigned>(*day_value))};
    if (!date.ok() || *hour_value > 23 || *minute_value > 59 || second_value > 59) return std::nullopt;
    const auto at = sys_days(date) + hours(*hour_value) + minutes(*minute_value - *offset) + seconds(second_value) + milliseconds(milliseconds_value);
    return duration_cast<milliseconds>(at.time_since_epoch()).count();
}

Composite::Composite(CompositeConfig config, server::Fetch fetch, server::Turn& turn, http_security::Clock now)
    : config_(std::move(config)), origin_(authority_origin(config_.cernere_url)), fetch_(std::move(fetch)), now_(std::move(now)),
      project_credential_(turn, now_, [this] { return authenticate_project(); }) {
    if (config_.client_id.empty() || config_.client_secret.empty() || config_.project_key.empty()) {
        throw CompositeError("Composite project clientId, clientSecret and projectKey are required");
    }
}

TimedToken Composite::authenticate_project() const {
    const Json body{{"grant_type", "project_credentials"}, {"client_id", config_.client_id}, {"client_secret", config_.client_secret}};
    const auto response = fetch_(origin_ + "/api/auth/login", json_request(body, kExchangeTimeoutMs));
    if (!response.ok()) throw CompositeError("Cernere project authentication failed (" + std::to_string(response.status) + ")");
    const Json value = read_json(response);
    const auto token = server::string_field(value, "accessToken");
    const auto* expires_in = server::field(value, "expiresIn");
    const auto* project = server::field(value, "project");
    const double seconds = expires_in && expires_in->is_number() ? lapilli::json::js_number_value(*expires_in) : 0;
    if (server::string_field(value, "tokenType") != "project" || !token || !(seconds > 60) || !project ||
        server::string_field(*project, "key") != config_.project_key) {
        throw CompositeError("Invalid project credential response");
    }
    return {*token, static_cast<double>(now_()) + (seconds - 60) * 1000};
}

Json Composite::post(const std::string& path, const Json& body, int timeout_ms) {
    auto request = json_request(body, timeout_ms);
    request.headers.emplace_back("authorization", "Bearer " + project_credential_.get());
    const auto response = fetch_(origin_ + path, request);
    if (!response.ok()) {
        if (response.status == 401) project_credential_.forget();
        throw AuthorityError(response.status);
    }
    return read_json(response);
}

Json Composite::authority(const std::string& action, const Json& body) {
    return post("/api/auth/service/" + action, body, kAuthorityTimeoutMs);
}

ExchangeResult Composite::exchange(const std::string& code, const std::string& verifier) {
    // code は使われた後かもしれないので、失敗しても送り直さない。
    const Json value = post("/api/auth/exchange", Json{{"code", code}, {"code_verifier", verifier}}, kExchangeTimeoutMs);
    const auto project_token = server::string_field(value, "projectToken");
    const auto user = read_user(value);
    if (!project_token || project_token->empty() || server::field(value, "accessToken") || server::field(value, "refreshToken") || !user) {
        throw CompositeError("Invalid Cernere exchange response");
    }
    return {*project_token, *user};
}

BoundSession Composite::read_metadata(const Json& value) const {
    const auto project_key = server::string_field(value, "projectKey");
    const auto expires_at = server::string_field(value, "expiresAt");
    const auto expires_at_ms = expires_at ? parse_iso_time(*expires_at) : std::nullopt;
    const auto user = read_user(value);
    if (!project_key || !expires_at_ms || *expires_at_ms <= now_() || !user) throw CompositeError("Invalid service authority response");
    BoundSession out;
    out.user = *user;
    out.project_key = *project_key;
    out.expires_at = *expires_at;
    out.expires_at_ms = *expires_at_ms;
    return out;
}

Json Composite::live_credentials(const BoundSession& session) const {
    if (session.expires_at_ms <= now_()) throw CompositeError("Service session expired; sign in again");
    return Json{{"projectToken", session.project_token}, {"sessionBinding", session.session_binding}};
}

BoundSession Composite::bind(const std::string& project_token, const std::string& opaque_session_id) {
    const std::string binding = sha256_base64url(opaque_session_id);
    auto out = read_metadata(authority("bind", Json{{"projectToken", project_token}, {"sessionBinding", binding}}));
    out.project_token = project_token;
    out.session_binding = binding;
    return out;
}

BoundSession Composite::check(const BoundSession& session) {
    auto out = read_metadata(authority("check", live_credentials(session)));
    if (out.user != session.user || out.project_key != session.project_key) throw CompositeError("Service session identity changed");
    out.project_token = session.project_token;
    out.session_binding = session.session_binding;
    return out;
}

void Composite::revoke(const BoundSession& session) {
    const Json result = authority("revoke", live_credentials(session));
    const auto* revoked = server::field(result, "revoked");
    if (!revoked || *revoked != Json(true)) throw CompositeError("Service session revocation was not confirmed");
}

std::string Composite::run(const BoundSession& session, const ServiceOperation& operation, const std::function<bool()>& authorize,
                           const std::function<std::string()>& execute) {
    Json body = live_credentials(session);
    const std::string request_id = portus::uuidv4();
    body["action"] = operation.action;
    body["resource"] = operation.resource;
    body["requestId"] = request_id;
    body["contentDigest"] = sha256_base64url(operation.body);
    const Json permission = authority("authorize", body);
    const auto permit = server::string_field(permission, "permit");
    const auto* expires_in = server::field(permission, "expiresIn");
    if (!permit || !is_opaque_token(*permit) || !expires_in || *expires_in != Json(kPermitSeconds) || server::string_field(permission, "risk") != kRisk) {
        throw CompositeError("Invalid service operation permit or risk mismatch");
    }
    body["permit"] = *permit;
    const Json consumed = authority("consume", body);
    const auto* allowed = server::field(consumed, "allowed");
    if (!allowed || *allowed != Json(true) || server::string_field(consumed, "requestId") != request_id || server::string_field(consumed, "risk") != kRisk) {
        throw CompositeError("Service operation was not authorized");
    }
    if (!authorize()) throw CompositeError("Service resource access denied");
    return execute();
}

} // namespace ostiarius::cernere
