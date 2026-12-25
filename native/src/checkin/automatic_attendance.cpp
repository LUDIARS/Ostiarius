// Domain: attendance-delivery
#include "checkin/automatic_attendance.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

#include "lapilli/crypto.hpp"
#include "lapilli/text.hpp"
#include "portus/url.hpp"
#include "server/message.hpp"
#include "webauthn/base64.hpp"

namespace ostiarius::checkin {

namespace {

using lapilli::Json;

constexpr std::size_t kMaxChallengeLength = 8192;
constexpr std::size_t kMinSecretLength = 32;
constexpr std::size_t kMaxSubjectLength = 512;
constexpr double kMaxLifetimeMs = 60'000;

bool is_base64url_text(std::string_view text) noexcept {
    return std::all_of(text.begin(), text.end(), [](char c) {
        return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
    });
}

double finite_field(const Json& object, std::string_view key) {
    const auto* value = server::field(object, key);
    return value && value->is_number() ? lapilli::json::js_number_value(*value) : std::nan("");
}

} // namespace

std::optional<FacilityChallenge> verify_facility_challenge(std::string_view raw, const std::string& secret, const std::string& facility_id,
                                                           const std::string& lan_id, std::int64_t now) {
    if (raw.size() > kMaxChallengeLength || lapilli::text::js_length(secret) < kMinSecretLength) return std::nullopt;
    const auto dot = raw.find('.');
    if (dot == std::string_view::npos) return std::nullopt;
    const auto payload = raw.substr(0, dot);
    const auto signature = raw.substr(dot + 1);
    if (payload.empty() || signature.empty() || !is_base64url_text(payload) || !is_base64url_text(signature)) return std::nullopt;
    if (!lapilli::crypto::constant_time_equal(webauthn::node_base64_decode(signature), lapilli::crypto::hmac_sha256(secret, payload))) {
        return std::nullopt;
    }
    const auto value = webauthn::parse_client_data(lapilli::text::sanitize_utf8(webauthn::node_base64_decode(payload)));
    if (!value) return std::nullopt;
    const auto sub = server::string_field(value, "sub");
    const auto nonce = server::string_field(value, "nonce");
    const double issued_at = finite_field(*value, "issuedAt");
    const double expires_at = finite_field(*value, "expiresAt");
    const auto current = static_cast<double>(now);
    if (server::string_field(value, "purpose") != "glab-facility-attendance" || server::string_field(value, "facilityId") != facility_id ||
        server::string_field(value, "lanId") != lan_id) {
        return std::nullopt;
    }
    if (!sub || sub->empty() || lapilli::text::js_length(*sub) > kMaxSubjectLength) return std::nullopt;
    if (!nonce || nonce->size() < 16 || nonce->size() > 128 || !is_base64url_text(*nonce)) return std::nullopt;
    if (!std::isfinite(issued_at) || !std::isfinite(expires_at) || issued_at > current || expires_at <= current ||
        expires_at <= issued_at || expires_at - issued_at > kMaxLifetimeMs) {
        return std::nullopt;
    }
    return FacilityChallenge{*sub, *nonce, expires_at};
}

std::optional<AutomaticAttendanceConfig> automatic_attendance_config(const config::Env& env, bool is_tls) {
    AutomaticAttendanceConfig out;
    out.secret = env("OSTIARIUS_GLAB_ATTENDANCE_SECRET").value_or("");
    out.origin = env("OSTIARIUS_GLAB_ORIGIN").value_or("");
    if (out.secret.empty() && out.origin.empty()) return std::nullopt;
    out.interface_name = lapilli::text::js_trim(env("OSTIARIUS_COCOIRU_LAN_INTERFACE").value_or(""));
    if (lapilli::text::js_length(out.secret) < kMinSecretLength || out.origin.empty() || out.interface_name.empty() || !is_tls) {
        throw std::runtime_error("Incomplete GLab facility attendance configuration");
    }
    portus::Url url;
    if (!portus::parse_url(out.origin, url) || url.scheme != "https" || url.origin() != out.origin || !url.userinfo.empty()) {
        throw std::runtime_error("GLab origin must be an HTTPS origin");
    }
    return out;
}

} // namespace ostiarius::checkin
