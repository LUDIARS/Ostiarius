// Domain: gateway-bootstrap
#pragma once
// server/config.ts の移植。env 解決 (CONTRACTS.md §3 の config 表)。
//
// listen port / data dir / 鍵パス / sync 間隔は default を許す。認証・同期に必須なもの
// (LAN_ID / FACILITY_ID / CERNERE_* / RP_ID / PWA_ORIGIN / KIOSK_TOKEN) は未設定なら起動を止める。
//
// 数値の項目は Node 版と同じく Number(text) の結果 (double、NaN もありうる) をそのまま持つ。
// 値の検査は使う側 (Node 版と同じ場所) に任せる。

#include <filesystem>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "config/env.hpp"
#include "config/facility_location.hpp"
#include "config/service_link_config.hpp"
#include "config/tls_config.hpp"

namespace ostiarius::config {

/** requireEnv の失敗 (Node 版は console.error のあと process.exit(1))。what() はその文言。 */
class MissingEnvError : public std::runtime_error {
public:
    explicit MissingEnvError(std::string name);
    const std::string& name() const noexcept { return name_; }

private:
    std::string name_;
};

/** その他の設定エラー (origin の形・Cernere の service 資格情報)。 */
class ConfigError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

enum class ConsentSource { cernere, local };

struct OstiariusConfig {
    double port = 0;
    std::string lanId;
    std::string facilityId;
    std::optional<FacilityLocation> facilityLocation;
    std::string cernereBaseUrl;
    std::string cernereFrontendUrl;
    std::string cernereServiceToken;
    std::string rpId;
    std::string pwaOrigin;
    TlsConfig tls;
    std::string lanHostname;
    std::filesystem::path keyPath;
    std::string privateKeyPem;
    std::string aedilisBaseUrl;
    std::string aedilisAdminToken;
    std::string label;
    std::filesystem::path dataDir;
    std::filesystem::path dbPath;
    double syncIntervalMs = 0;
    double challengeTtlMs = 0;
    std::string wifiSsid;
    std::string wifiPassword;
    std::string cernereProjectClientId;
    std::string cernereProjectClientSecret;
    /** Cernere との、サービスどうしの接続。無ければ HTTP で頼む。 */
    std::optional<ServiceLinkConfig> serviceLink;
    std::vector<std::string> legacyMethods;
    std::string kioskToken;
    std::string faceSidecarUrl;
    double faceMatchThreshold = 0;
    double faceMargin = 0;
    double livenessThreshold = 0;
    bool faceChallengeRequired = true;
    ConsentSource consentSource = ConsentSource::cernere;
    std::string backupDir;
    std::string aedilisGatewayToken;
    std::vector<std::string> staffRoles;
    double eventRetentionDays = 0;
    double dailyOverrideLimit = 0;
};

/** `default_data_dir` は OSTIARIUS_DATA 未設定時の置き場 (Node 版はリポジトリの data/)。
 *  必須値が無ければ MissingEnvError、形が不正なら ConfigError / FacilityIdConfigError / TlsConfigError。 */
OstiariusConfig load_config(const Env& env, const std::filesystem::path& default_data_dir);

/** new URL(value) が HTTP(S) の origin (資格情報・path・query・fragment なし) なら URL#origin を返す。 */
std::string normalize_http_origin(std::string_view name, std::string_view value);

/** Node の path.resolve(p) (cwd 基準で絶対化・正規化し、末尾の区切りを落とす)。 */
std::filesystem::path resolve_path(const std::filesystem::path& path);

std::string_view to_string(ConsentSource value) noexcept;

} // namespace ostiarius::config
