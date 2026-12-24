// Domain: gateway-bootstrap
// 段1の物差し: 設定の読み込み (config.ts / tls-config.ts / lan-https-port.ts) が Node 版と同じ答えを出すこと。
// fixture は scripts/native/make-fixtures.ts が Node 版の関数から作る。
#include <cmath>
#include <limits>
#include <map>
#include <string>

#include "config/config.hpp"
#include "config/facility_id.hpp"
#include "lapilli/fs.hpp"
#include "lapilli/json.hpp"
#include "lapilli/test/check.hpp"

namespace cfg = ostiarius::config;

namespace {

const lapilli::Json& fixture() {
    static const lapilli::Json value =
        lapilli::json::parse(lapilli::fs::read_file_or_throw(OSTIARIUS_NATIVE_FIXTURES "/config.json", 4 << 20));
    return value;
}

cfg::Env env_of(const lapilli::Json& values) {
    std::map<std::string, std::string, std::less<>> map;
    for (const auto& [key, value] : values.items()) map.emplace(key, value.get<std::string>());
    return cfg::env_from_map(std::move(map));
}

// JSON.stringify: NaN と ±Infinity は null。
lapilli::Json number(double value) { return std::isfinite(value) ? lapilli::Json(value) : lapilli::Json(nullptr); }

lapilli::Json strings(const std::vector<std::string>& values) {
    lapilli::Json out = lapilli::Json::array();
    for (const auto& value : values) out.push_back(value);
    return out;
}

lapilli::Json tls_json(const cfg::TlsConfig& tls) {
    if (!tls.enabled) return {{"enabled", false}};
    return {{"enabled", true}, {"hostname", tls.hostname}, {"certificatePem", tls.certificate_pem}, {"privateKeyPem", tls.private_key_pem}};
}

// JSON.stringify(loadConfig()) と同じ形 (キーの順も同じ)。
lapilli::Json config_json(const cfg::OstiariusConfig& c) {
    lapilli::Json out;
    out["port"] = number(c.port);
    out["lanId"] = c.lanId;
    out["facilityId"] = c.facilityId;
    out["facilityLocation"] = c.facilityLocation ? lapilli::Json{{"lat", c.facilityLocation->lat},
                                                                 {"lon", c.facilityLocation->lon},
                                                                 {"radiusM", c.facilityLocation->radiusM}}
                                                 : lapilli::Json(nullptr);
    out["cernereBaseUrl"] = c.cernereBaseUrl;
    out["cernereFrontendUrl"] = c.cernereFrontendUrl;
    out["cernereServiceToken"] = c.cernereServiceToken;
    out["rpId"] = c.rpId;
    out["pwaOrigin"] = c.pwaOrigin;
    out["tls"] = tls_json(c.tls);
    out["lanHostname"] = c.lanHostname;
    out["keyPath"] = c.keyPath.generic_string();
    out["privateKeyPem"] = c.privateKeyPem;
    out["aedilisBaseUrl"] = c.aedilisBaseUrl;
    out["aedilisAdminToken"] = c.aedilisAdminToken;
    out["label"] = c.label;
    out["dataDir"] = c.dataDir.generic_string();
    out["dbPath"] = c.dbPath.generic_string();
    out["syncIntervalMs"] = number(c.syncIntervalMs);
    out["challengeTtlMs"] = number(c.challengeTtlMs);
    out["wifiSsid"] = c.wifiSsid;
    out["wifiPassword"] = c.wifiPassword;
    out["cernereProjectClientId"] = c.cernereProjectClientId;
    out["cernereProjectClientSecret"] = c.cernereProjectClientSecret;
    out["legacyMethods"] = strings(c.legacyMethods);
    out["kioskToken"] = c.kioskToken;
    out["faceSidecarUrl"] = c.faceSidecarUrl;
    out["faceMatchThreshold"] = number(c.faceMatchThreshold);
    out["faceMargin"] = number(c.faceMargin);
    out["livenessThreshold"] = number(c.livenessThreshold);
    out["faceChallengeRequired"] = c.faceChallengeRequired;
    out["consentSource"] = std::string(cfg::to_string(c.consentSource));
    out["backupDir"] = c.backupDir;
    out["aedilisGatewayToken"] = c.aedilisGatewayToken;
    out["staffRoles"] = strings(c.staffRoles);
    out["eventRetentionDays"] = number(c.eventRetentionDays);
    out["dailyOverrideLimit"] = number(c.dailyOverrideLimit);
    return out;
}

} // namespace

LAPILLI_TEST("resolve_tls_config matches resolveTlsConfig") {
    for (const auto& c : fixture().at("tls")) {
        try {
            const auto tls = cfg::resolve_tls_config(env_of(c.at("env")));
            LAPILLI_CHECK(c.contains("output"));
            if (c.contains("output")) LAPILLI_CHECK_EQ(tls_json(tls), c.at("output"));
        } catch (const cfg::TlsConfigError& e) {
            if (!c.contains("error")) std::fprintf(stderr, "  env %s: %s\n", c.at("env").dump().c_str(), e.what());
            LAPILLI_CHECK(c.contains("error"));
            if (c.contains("error")) LAPILLI_CHECK_EQ(std::string(e.what()), c.at("error").get<std::string>());
        }
    }
}

LAPILLI_TEST("resolve_lan_https_port matches resolveLanHttpsPort") {
    for (const auto& c : fixture().at("lanHttpsPort")) {
        const auto value = c.at("value").is_null() ? std::nullopt : std::optional<std::string>(c.at("value").get<std::string>());
        const double primary = c.at("primaryPort").is_null() ? std::numeric_limits<double>::quiet_NaN() : c.at("primaryPort").get<double>();
        lapilli::Json actual;
        try {
            const auto port = cfg::resolve_lan_https_port(value ? std::optional<std::string_view>(*value) : std::nullopt, primary,
                                                          c.at("tlsEnabled").get<bool>());
            actual = {{"output", port ? lapilli::Json(*port) : lapilli::Json(nullptr)}};
        } catch (const cfg::TlsConfigError& e) {
            actual = {{"error", e.what()}};
        }
        lapilli::Json expected = c;
        expected.erase("value");
        expected.erase("primaryPort");
        expected.erase("tlsEnabled");
        if (actual != expected) std::fprintf(stderr, "  value %s\n", c.at("value").dump().c_str());
        LAPILLI_CHECK_EQ(actual, expected);
    }
}

LAPILLI_TEST("load_config matches loadConfig") {
    for (const auto& c : fixture().at("config")) {
        lapilli::Json actual;
        try {
            actual = {{"output", config_json(cfg::load_config(env_of(c.at("env")), "/unused"))}};
        } catch (const cfg::MissingEnvError& e) {
            actual = {{"exit", e.what()}};
        } catch (const std::exception& e) {
            actual = {{"error", e.what()}};
        }
        lapilli::Json expected = c;
        expected.erase("env");
#ifdef _WIN32
        // fixture の絶対パスは POSIX 形 (Windows ではドライブ名が付く)。パス以外を比べる。
        if (actual.contains("output") && expected.contains("output")) {
            for (const char* key : {"keyPath", "dataDir", "dbPath"}) actual["output"][key] = expected["output"][key];
        }
#endif
        if (actual != expected) std::fprintf(stderr, "  env %s\n  got %s\n", c.at("env").dump().c_str(), actual.dump().c_str());
        LAPILLI_CHECK_EQ(actual, expected);
    }
}
