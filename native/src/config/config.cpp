// Domain: gateway-bootstrap
#include "config/config.hpp"

#include "config/facility_id.hpp"
#include "http_security/host_allowlist.hpp"
#include "lapilli/js_math.hpp"
#include "lapilli/text.hpp"
#include "lapilli/url.hpp"

namespace ostiarius::config {

namespace {

std::string message_for(const std::string& name) {
    return "[ostiarius] " + name + " が未設定です。 .env.secrets / .env / host env のいずれかで指定してください。";
}

std::string require_env(const Env& env, const char* name) {
    const auto raw = env(name);
    std::string trimmed = raw ? lapilli::text::js_trim(*raw) : std::string();
    if (trimmed.empty()) throw MissingEnvError(name);
    return trimmed;
}

std::string optional_env(const Env& env, const char* name, std::string_view fallback) {
    const auto raw = env(name);
    std::string trimmed = raw ? lapilli::text::js_trim(*raw) : std::string();
    return trimmed.empty() ? std::string(fallback) : trimmed;
}

// .replace(/\/+$/, '')
std::string strip_trailing_slashes(std::string text) {
    while (!text.empty() && text.back() == '/') text.pop_back();
    return text;
}

// .split(',').map((v) => v.trim()).filter(Boolean)
std::vector<std::string> split_list(std::string_view text) {
    std::vector<std::string> out;
    for (const auto& item : lapilli::text::split(text, ',')) {
        std::string trimmed = lapilli::text::js_trim(item);
        if (!trimmed.empty()) out.push_back(std::move(trimmed));
    }
    return out;
}

double number_env(const Env& env, const char* name, std::string_view fallback) {
    return lapilli::js_math::js_to_number(optional_env(env, name, fallback));
}

std::filesystem::path from_utf8(std::string_view text) { return std::filesystem::path(std::u8string(text.begin(), text.end())); }

} // namespace

MissingEnvError::MissingEnvError(std::string name) : std::runtime_error(message_for(name)), name_(std::move(name)) {}

std::string normalize_http_origin(std::string_view name, std::string_view value) {
    const auto url = lapilli::url::parse(value);
    if (!url) throw ConfigError(std::string(name) + " must be an absolute HTTP(S) origin");
    if ((url->protocol != "http:" && url->protocol != "https:") || !url->username.empty() || !url->password.empty() ||
        url->pathname != "/" || !url->search.empty() || !url->hash.empty()) {
        throw ConfigError(std::string(name) + " must be an HTTP(S) origin without credentials, path, query, or fragment");
    }
    return url->origin();
}

std::filesystem::path resolve_path(const std::filesystem::path& path) {
    auto resolved = std::filesystem::absolute(path).lexically_normal();
    if (!resolved.has_filename() && resolved.has_relative_path()) resolved = resolved.parent_path();
    return resolved;
}

std::string_view to_string(ConsentSource value) noexcept { return value == ConsentSource::local ? "local" : "cernere"; }

OstiariusConfig load_config(const Env& env, const std::filesystem::path& default_data_dir) {
    // 評価順は Node 版の object literal と同じ (どの設定エラーが先に出るかを揃える)。
    OstiariusConfig c;
    const auto data_raw = env("OSTIARIUS_DATA");
    const std::string data_trimmed = data_raw ? lapilli::text::js_trim(*data_raw) : std::string();
    c.dataDir = resolve_path(data_trimmed.empty() ? default_data_dir : from_utf8(data_trimmed));
    c.cernereBaseUrl = strip_trailing_slashes(require_env(env, "CERNERE_BASE_URL"));
    const auto frontend_raw = env("CERNERE_FRONTEND_URL");
    const std::string frontend = frontend_raw ? lapilli::text::js_trim(*frontend_raw) : std::string();
    if (!frontend.empty()) {
        c.cernereFrontendUrl = normalize_http_origin("CERNERE_FRONTEND_URL", frontend);
    } else {
        const auto base = lapilli::url::parse(c.cernereBaseUrl);
        if (!base) throw ConfigError("Invalid URL"); // new URL() の TypeError
        c.cernereFrontendUrl = normalize_http_origin("CERNERE_BASE_URL", base->origin());
    }
    c.port = number_env(env, "OSTIARIUS_PORT", "17590");
    c.lanId = require_env(env, "OSTIARIUS_LAN_ID");
    c.facilityId = resolve_facility_id(require_env(env, "OSTIARIUS_FACILITY_ID"));
    c.facilityLocation = resolve_facility_location(env);
    c.cernereServiceToken = optional_env(env, "CERNERE_SERVICE_TOKEN", "");
    c.rpId = require_env(env, "OSTIARIUS_RP_ID");
    c.pwaOrigin = normalize_http_origin("OSTIARIUS_PWA_ORIGIN", require_env(env, "OSTIARIUS_PWA_ORIGIN"));
    c.tls = resolve_tls_config(env);
    // toLowerCase: Host 許可リストと比べる名前なので、そこで一致しうる文字 (ASCII と latin1) を扱う。
    c.lanHostname = http_security::lower_host_name(optional_env(env, "OSTIARIUS_LAN_HOSTNAME", ""));
    const std::string key_path = optional_env(env, "OSTIARIUS_KEY_PATH", "");
    c.keyPath = resolve_path(key_path.empty() ? c.dataDir / "gateway.key" : from_utf8(key_path));
    c.privateKeyPem = optional_env(env, "OSTIARIUS_PRIVATE_KEY", "");
    c.aedilisBaseUrl = strip_trailing_slashes(optional_env(env, "AEDILIS_BASE_URL", ""));
    c.aedilisAdminToken = optional_env(env, "AEDILIS_ADMIN_TOKEN", "");
    c.label = optional_env(env, "OSTIARIUS_LABEL", "");
    c.dbPath = c.dataDir / "ostiarius.db";
    c.syncIntervalMs = number_env(env, "OSTIARIUS_SYNC_INTERVAL_MS", "900000");
    c.challengeTtlMs = number_env(env, "OSTIARIUS_CHALLENGE_TTL_MS", "120000");
    c.wifiSsid = optional_env(env, "OSTIARIUS_WIFI_SSID", "");
    c.wifiPassword = optional_env(env, "OSTIARIUS_WIFI_PASSWORD", "");
    c.cernereProjectClientId = optional_env(env, "CERNERE_PROJECT_CLIENT_ID", "");
    c.cernereProjectClientSecret = optional_env(env, "CERNERE_PROJECT_CLIENT_SECRET", "");
    c.legacyMethods = split_list(optional_env(env, "OSTIARIUS_LEGACY_METHODS", ""));
    c.kioskToken = require_env(env, "OSTIARIUS_KIOSK_TOKEN");
    c.faceSidecarUrl = strip_trailing_slashes(optional_env(env, "OSTIARIUS_FACE_SIDECAR_URL", "http://127.0.0.1:17591"));
    c.faceMatchThreshold = number_env(env, "OSTIARIUS_FACE_MATCH_THRESHOLD", "0.62");
    c.faceMargin = number_env(env, "OSTIARIUS_FACE_MARGIN", "0.08");
    c.livenessThreshold = number_env(env, "OSTIARIUS_LIVENESS_THRESHOLD", "0.90");
    c.faceChallengeRequired = optional_env(env, "OSTIARIUS_FACE_CHALLENGE", "required") == "required";
    // 旧 OSTIARIUS_FACE_TEMPLATE_SOURCE も後方互換で受ける。
    const std::string consent = optional_env(env, "OSTIARIUS_FACE_CONSENT_SOURCE",
                                             optional_env(env, "OSTIARIUS_FACE_TEMPLATE_SOURCE", "cernere"));
    c.consentSource = consent == "local" ? ConsentSource::local : ConsentSource::cernere;
    c.backupDir = optional_env(env, "OSTIARIUS_BACKUP_DIR", "");
    c.aedilisGatewayToken = optional_env(env, "AEDILIS_GATEWAY_TOKEN", "");
    c.staffRoles = split_list(optional_env(env, "OSTIARIUS_STAFF_ROLES", "staff,admin"));
    c.eventRetentionDays = number_env(env, "OSTIARIUS_EVENT_RETENTION_DAYS", "90");
    c.dailyOverrideLimit = number_env(env, "OSTIARIUS_STAFF_OVERRIDE_DAILY_LIMIT", "20");

    // Cernere の service Bearer を用意できるか (project client credential か、手発行の固定 token)。
    if (!(!c.cernereProjectClientId.empty() && !c.cernereProjectClientSecret.empty()) && c.cernereServiceToken.empty()) {
        throw ConfigError(
            "CERNERE_PROJECT_CLIENT_ID / CERNERE_PROJECT_CLIENT_SECRET (Excubitor が注入) か CERNERE_SERVICE_TOKEN のどちらかが必要です");
    }
    c.serviceLink = resolve_service_link_config(env, !c.cernereProjectClientId.empty() && !c.cernereProjectClientSecret.empty());
    return c;
}

} // namespace ostiarius::config
