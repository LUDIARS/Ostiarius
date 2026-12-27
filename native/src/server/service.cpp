// Domain: gateway-bootstrap
#include "server/service.hpp"

#include <algorithm>
#include <stdexcept>

#include "attestation/location_statement.hpp"
#include "cernere/consent_outbox.hpp"
#include "cernere/credential_sync.hpp"
#include "cernere/face_sync.hpp"
#include "checkin/attendance_outbox.hpp"
#include "checkin/attendance_sender.hpp"
#include "checkin/gateway_registration.hpp"
#include "checkin/login_checkin.hpp"
#include "face/backup.hpp"
#include "http_security/host_allowlist.hpp"
#include "http_security/security_headers.hpp"
#include "http_security/venue_lan.hpp"
#include "lan_dns/cloudflare.hpp"
#include "lapilli/fs.hpp"
#include "lapilli/text.hpp"
#include "net/lan_route.hpp"
#include "routes/automatic_checkin_routes.hpp"
#include "routes/chain_routes.hpp"
#include "routes/checkin_chains.hpp"
#include "routes/cocoiru_routes.hpp"
#include "routes/enroll_chains.hpp"
#include "routes/enroll_routes.hpp"
#include "routes/face_routes.hpp"
#include "routes/mobile_checkin_routes.hpp"
#include "routes/onsite_mfa_routes.hpp"
#include "routes/passkey_routes.hpp"
#include "routes/review_routes.hpp"
#include "routes/staff_routes.hpp"
#include "routes/venue_registration_routes.hpp"
#include "server/portus_server.hpp"
#include "server/stoppable_wait.hpp"

namespace ostiarius::server {

using lapilli::Json;

namespace {

constexpr std::int64_t kProximityChallengeTtlMs = 60'000;
constexpr std::chrono::hours kEventRotationInterval{24};
constexpr std::chrono::seconds kAttendanceRetryInterval{30};
constexpr std::chrono::seconds kConsentRetryInterval{60};
constexpr std::chrono::seconds kEnrollmentSweepInterval{60};
constexpr std::chrono::hours kBackupInterval{24};
constexpr std::int64_t kBackupGenerations = 7;
constexpr std::chrono::milliseconds kRegistrationRetryDelay{5'000};
constexpr const char* kFaceModelId = "insightface/glintr100@1";
/** 正本の DB と同じ場所に、別のファイルで置く。 */
constexpr const char* kStaffChainsFile = "chain-records.db";
constexpr const char* kGuestChainsFile = "chain-records-guest.db";
constexpr int kDrainTimeoutMs = 10'000;
constexpr const char* kDefaultVersion = "0.1.0";

/** `config.port` は Node 版と同じく Number() の結果。待ち受けられる番号でなければ起動しない。 */
std::int64_t listen_port(double port) {
    if (!(port >= 0 && port <= 65535) || port != static_cast<double>(static_cast<std::int64_t>(port))) {
        throw std::runtime_error("OSTIARIUS_PORT は 0〜65535 の整数を指定してください");
    }
    return static_cast<std::int64_t>(port);
}

std::int64_t to_ttl_ms(double value) { return value > 0 ? static_cast<std::int64_t>(value) : 0; }

checkin::PasskeyCheckinDeps passkey_deps(const config::OstiariusConfig& config, store::Store& db, http_security::ChallengeStore& challenges,
                                         const attestation::GatewayKey& key, checkin::AttendanceSender send) {
    return {db, challenges, config.lanId, config.facilityId, config.rpId, config.pwaOrigin, key, std::move(send)};
}

face::FaceFlowOptions face_options(const config::OstiariusConfig& config) {
    return {config.faceMatchThreshold, config.faceMargin, config.livenessThreshold, config.faceChallengeRequired};
}

bool has_project_credentials(const config::OstiariusConfig& config) {
    return !config.cernereProjectClientId.empty() && !config.cernereProjectClientSecret.empty();
}

/** 固定 token は、project client credential が無いときの運用者の一時確認用。 */
cernere::ServiceTokenProvider service_token(const config::OstiariusConfig& config, const Fetch& fetch, Turn& turn) {
    if (!has_project_credentials(config)) {
        return cernere::static_service_token_provider(config.cernereServiceToken);
    }
    return cernere::make_service_token_provider({config.cernereBaseUrl, config.cernereProjectClientId, config.cernereProjectClientSecret}, fetch, turn);
}

/** 運用者が選んだ会場のインタフェースに、同じサブネットから届いた要求か。 */
std::function<bool(const Request&)> venue_lan_guard(std::string interface_name) {
    return [interface_name = std::move(interface_name)](const Request& request) {
        return http_security::is_on_venue_lan({transport_facts(request).forwarded, request.remote_address, request.local_address}, interface_name);
    };
}

bool has_method(const std::vector<std::string>& methods, std::string_view name) {
    return std::find(methods.begin(), methods.end(), name) != methods.end();
}

} // namespace

Service::Service(config::OstiariusConfig config, const config::Env& env, LogLine log)
    : config_(std::move(config)),
      version_(env("npm_package_version").value_or(kDefaultVersion)),
      log_(std::move(log)),
      automatic_attendance_(checkin::automatic_attendance_config(env, config_.tls.enabled)),
      lan_https_port_(config::resolve_lan_https_port(env("OSTIARIUS_LAN_HTTPS_PORT"), config_.port, config_.tls.enabled)),
      startup_lan_dns_(lan_dns::update_at_startup(
          env, [](const std::string& url, const portus::FetchRequest& request) { return portus::fetch(url, request); }, net::network_interfaces())),
      cocoiru_config_(cocoiru::native_config(env, config_.tls.enabled)),
      fetch_(make_fetch(turn_, cancel_)),
      db_(store::Store::open(config_.dbPath)),
      key_(attestation::load_or_create_key_pair(config_.privateKeyPem, config_.keyPath)),
      challenges_(to_ttl_ms(config_.challengeTtlMs)),
      proximity_challenges_(kProximityChallengeTtlMs),
      kiosk_authorization_(config_.kioskToken),
      checkin_passkey_(passkey_deps(config_, db_, challenges_, key_.key,
                                    checkin::make_attendance_sender(config_.aedilisBaseUrl, config_.aedilisGatewayToken, fetch_))),
      identity_passkey_(passkey_deps(config_, db_, challenges_, key_.key,
                                     checkin::make_attendance_sender(config_.aedilisBaseUrl, config_.aedilisGatewayToken, fetch_)),
                        [this](const std::string& session_id) { identity_sessions_.issue(session_id); }),
      proximity_passkey_(passkey_deps(config_, db_, proximity_challenges_, key_.key,
                                      checkin::make_attendance_sender(config_.aedilisBaseUrl, config_.aedilisGatewayToken, fetch_)),
                         [this](const std::string& session_id) { identity_sessions_.issue(session_id); }),
      staff_passkey_(passkey_deps(config_, db_, challenges_, key_.key, {})),
      mfa_passkey_(passkey_deps(config_, db_, challenges_, key_.key, {})),
      face_keys_(face::load_local_face_keys(config_.dataDir)),
      sidecar_(config_.faceSidecarUrl, fetch_),
      face_flow_(db_, identity_sessions_, sidecar_, [this] { return face::build_face_roster(db_, face_keys_, kFaceModelId, db_.now()); },
                 face_options(config_)),
      service_token_(service_token(config_, fetch_, turn_)) {
    if (key_.source == attestation::KeySource::generated) {
        log_("[ostiarius] 新規 Ed25519 鍵を生成して保存: " + lapilli::fs::to_utf8(config_.keyPath));
    }
    const std::string lan_hostname = config_.tls.enabled ? config_.tls.hostname : config_.lanHostname;
    http_security::HostAllowlistOptions hosts;
    hosts.port = listen_port(config_.port);
    if (lan_https_port_) hosts.additional_ports.push_back(*lan_https_port_);
    hosts.lan_hostname = lan_hostname;

    AppOptions options;
    options.cors_origins = {config_.pwaOrigin};
    options.cors_scopes = {{std::string(routes::kOnsiteMfaApiPrefix), {config_.cernereFrontendUrl}, "GET,POST,OPTIONS"},
                           {std::string(routes::kVenueRegistrationApiPrefix), {config_.cernereFrontendUrl}, "POST,OPTIONS"}};
    if (automatic_attendance_) options.cors_scopes.push_back({"/checkin/automatic", {automatic_attendance_->origin}, ""});
    options.allowed_hosts = [resolver = std::make_shared<http_security::AllowedHostsResolver>(std::move(hosts))] { return (*resolver)(); };
    options.on_error = [this](std::string_view method, std::string_view path, std::string_view what) {
        log_("[ostiarius] " + std::string(method) + " " + std::string(path) + " で例外: " + std::string(what));
    };
    app_ = std::make_unique<App>(turn_, std::move(options));
    connect_cernere();
    add_status_routes();
    add_routes();

    db_.rotate_face_events(config_.eventRetentionDays);
    start_jobs();
}

Service::~Service() {
    stop_chains();
    cancel_->store(true);
    if (link_) link_->stop();
    for (auto& server : servers_) server->close();
}

void Service::stop_chains() {
    for (const auto& chains : {staff_chains_.get(), guest_chains_.get()}) {
        if (chains) chains->stop();
    }
}

/** Cernere とのつなぎ方を決める。鍵を置いた会場は、サービスどうしの接続だけを使う。 */
void Service::connect_cernere() {
    if (config_.serviceLink) {
        link_ = std::make_unique<wire::ServiceLink>(wire::ServiceLinkOptions{.link = *config_.serviceLink,
                                                                             .client_id = config_.cernereProjectClientId,
                                                                             .client_secret = config_.cernereProjectClientSecret,
                                                                             .log = log_},
                                                    turn_);
        identity_call_ = wire::identity_over_link(*link_, config_.facilityId);
        log_("[ostiarius] cernere service link: key=" + link_->key_sha256());
        return;
    }
    identity_call_ = cernere::identity_over_http(config_.cernereBaseUrl, service_token_, fetch_);
    if (has_project_credentials(config_)) {
        profiles_ = std::make_unique<cernere::ProfileClient>(
            cernere::ProfileClientConfig{.cernere_base_url = config_.cernereBaseUrl,
                                         .client_id = config_.cernereProjectClientId,
                                         .client_secret = config_.cernereProjectClientSecret},
            fetch_, turn_, log_);
    } else {
        log_("[ostiarius] CERNERE_PROJECT_CLIENT_ID/_SECRET 未設定 → vantan_user プロフィール enrichment は無効 "
             "(モバイルチェックインは department/grade/name を表示しません)");
    }
}

void Service::add_status_routes() {
    auto issue_location = attestation::create_location_statement_issuer({config_.lanId, config_.facilityId, config_.facilityLocation, key_.key, {}});
    net::LanBaseUrlOptions lan;
    lan.port = lan_https_port_.value_or(listen_port(config_.port));
    lan.protocol = config_.tls.enabled ? "https" : "http";
    if (config_.tls.enabled) lan.hostname = config_.tls.hostname;
    const auto resolve_lan_url = std::make_shared<net::LanBaseUrlResolver>(std::move(lan));

    app_->router().get("/api/health", [this, issue_location, resolve_lan_url](Context&) {
        const auto sidecar_health = sidecar_.health();
        const auto lan_url = (*resolve_lan_url)();
        // パスワード / Bearer を送る互換経路は TLS のときだけ使える (平文 LAN では 403)。
        Json methods = Json::array({"passkey"});
        if (config_.tls.enabled) {
            for (const auto& method : config_.legacyMethods) {
                if (method == "session" || method == "password") methods.push_back(method);
            }
        }
        Json body = Json{{"ok", true},
                         {"service", "ostiarius"},
                         {"version", version_},
                         {"lanUrl", lan_url ? Json(*lan_url) : Json(nullptr)},
                         {"lanId", config_.lanId},
                         {"facilityId", config_.facilityId},
                         {"credentials", db_.count_credentials()},
                         {"faceTemplates", db_.count_face_templates(store::FaceTemplateState::active)},
                         {"facePending", db_.count_face_templates(store::FaceTemplateState::pending)},
                         {"sidecar", Json{{"ok", sidecar_health.ok}, {"modelId", sidecar_health.model_id}}},
                         {"outbox", db_.count_outbox()},
                         {"methods", std::move(methods)},
                         {"lanTransport", config_.tls.enabled ? "https" : "http"},
                         {"startupLanDns", startup_lan_dns_},
                         {"secureContextMethods", http_security::kSecureContextMethods}};
        // 位置の宣言 (GLAB が probe で受け取り GPS チェックインへ中継する)。未設定の会場は省く。
        if (const auto statement = issue_location()) body["locationStatement"] = *statement;
        return json_response(body);
    });
    app_->router().get("/api/location", [issue_location](Context&) {
        const auto statement = issue_location();
        return statement ? json_response(Json{{"locationStatement", *statement}}) : error_response("location_not_configured", 404);
    });
    app_->router().get("/gateway-public-key", [this](Context&) {
        return json_response(Json{{"lanId", config_.lanId}, {"facilityId", config_.facilityId}, {"publicKeyPem", key_.public_key_pem}});
    });
}

void Service::add_routes() {
    auto& router = app_->router();
    const auto send_attendance = checkin::make_attendance_sender(config_.aedilisBaseUrl, config_.aedilisGatewayToken, fetch_);
    const auto make_chains = [this](const char* file) {
        return std::make_unique<chain::ScreenChains>(chain::ScreenChainsOptions{.records = config_.dbPath.parent_path() / file, .log = log_}, turn_);
    };
    staff_chains_ = make_chains(kStaffChainsFile);
    guest_chains_ = make_chains(kGuestChainsFile);
    routes::add_passkey_checkin_chain(*guest_chains_, checkin_passkey_);
    routes::add_checkin_routes(router, checkin_passkey_, guest_chains_.get());
    const routes::IdentityRouteDeps identity{identity_passkey_, kiosk_authorization_, identity_sessions_, config_.cernereFrontendUrl};
    routes::add_identity_routes(router, "", identity);
    routes::add_identity_routes(router, "/kiosk", identity);
    routes::add_proximity_routes(router, {kiosk_authorization_, identity_sessions_, proximity_passkey_, config_.pwaOrigin, config_.rpId},
                                 busy_proximity_);
    routes::add_kiosk_routes(router, {kiosk_authorization_, identity_sessions_, config_.pwaOrigin});

    checkin::LoginCheckinDeps login{config_.cernereBaseUrl, config_.facilityId, config_.lanId, challenges_, key_.key, {}, db_, fetch_, log_};
    if (link_) {
        login.profile = [this](const std::string& user_id) { return wire::profile_over_link(*link_, user_id); };
    } else if (profiles_) {
        login.profile = [this](const std::string& user_id) { return profiles_->get(user_id); };
    }
    if (has_method(config_.legacyMethods, "session")) routes::add_session_checkin_chain(*guest_chains_, {login, send_attendance, turn_});
    routes::add_mobile_checkin_routes(
        router, {config_.wifiSsid, config_.wifiPassword, config_.aedilisBaseUrl, has_method(config_.legacyMethods, "session"),
                 has_method(config_.legacyMethods, "password"), std::move(login),
                 send_attendance, guest_chains_.get()});
    add_identity_routes(send_attendance);
    staff_chains_->open();
    guest_chains_->open();
    routes::add_chain_routes(router, {*staff_chains_, *guest_chains_, staff_sessions_});
    add_lan_api_routes();
    add_venue_lan_routes();
}

void Service::add_lan_api_routes() {
    auto& router = app_->router();
    const cernere::SubmitOptions submit{config_.cernereBaseUrl, service_token_, fetch_};
    routes::add_onsite_mfa_routes(router, onsite_mfa_sessions_);
    routes::add_onsite_mfa_kiosk_routes(
        router, {kiosk_authorization_, face_flow_, mfa_passkey_,
                 {onsite_mfa_sessions_, key_.key, config_.lanId, config_.facilityId,
                  [submit](const std::string& attestation) { return cernere::submit_onsite_mfa_attestation(submit, attestation); }}});
    routes::add_venue_registration_routes(
        router, {venue_registration_nonces_, key_.key, config_.lanId, config_.facilityId,
                 [submit](const std::string& attestation) { return cernere::submit_venue_registration_attestation(submit, attestation); }});
}

/** 会場のインタフェースを指定した会場だけの経路。 */
void Service::add_venue_lan_routes() {
    auto& router = app_->router();
    if (cocoiru_config_) {
        cocoiru_authority_ = std::make_unique<cernere::Composite>(
            cernere::CompositeConfig{.cernere_url = config_.cernereBaseUrl,
                                     .project_key = cocoiru_config_->project_key,
                                     .client_id = cocoiru_config_->client_id,
                                     .client_secret = cocoiru_config_->client_secret},
            fetch_, turn_);
        cocoiru_sessions_ = std::make_unique<cocoiru::SessionStore>(*cocoiru_authority_, cocoiru_config_->project_key);
        routes::add_cocoiru_routes(router, {*cocoiru_sessions_, db_, challenges_, key_.key, cocoiru_config_->public_origin, config_.facilityId,
                                            config_.lanId, venue_lan_guard(cocoiru_config_->interface_name)});
    }
    if (automatic_attendance_) {
        routes::add_automatic_checkin_routes(router, {*automatic_attendance_, config_.facilityId, config_.lanId, key_.key,
                                                      venue_lan_guard(automatic_attendance_->interface_name)});
    }
}

void Service::add_identity_routes(const checkin::AttendanceSender& send_attendance) {
    auto& router = app_->router();
    const routes::FaceRouteDeps face{db_, face_flow_, kiosk_authorization_, key_.key, config_.lanId, config_.facilityId, send_attendance};
    routes::add_face_routes(router, "", face);
    routes::add_face_routes(router, "/kiosk", face);

    cernere::FaceSyncOptions sync{db_, identity_call_, config_.facilityId, log_};
    routes::add_staff_routes(router, {db_, staff_sessions_, staff_passkey_, face_keys_, key_.key, config_.lanId, config_.facilityId,
                                      config_.staffRoles, config_.dailyOverrideLimit, send_attendance,
                                      [sync = std::move(sync)] { return cernere::sync_face_data(sync).to_json(); }});

    const bool uses_cernere = config_.consentSource == config::ConsentSource::cernere;
    const cernere::StudentAuth student_auth(config_.cernereBaseUrl, service_token_, uses_cernere, fetch_);
    const cernere::ConsentClient consent(config_.cernereBaseUrl, identity_call_, config_.facilityId, fetch_);
    const routes::EnrollRouteDeps enroll{db_, staff_sessions_, enrollment_, face_keys_, sidecar_, student_auth, consent, uses_cernere,
                                         kFaceModelId, config_.facilityId, staff_chains_.get()};
    routes::add_enroll_chains(*staff_chains_, enroll);
    routes::add_enroll_routes(router, enroll);
    routes::add_review_routes(router, {staff_sessions_,
                                       {db_, face_keys_, enrollment_, kFaceModelId, config_.facilityId},
                                       {identity_call_, config_.facilityId, config_.staffRoles},
                                       student_auth, consent, uses_cernere, staff_chains_.get()});
}

void Service::start_cernere_sync() {
    const cernere::CredentialSyncOptions credentials{db_, identity_call_, config_.facilityId, log_};
    const cernere::FaceSyncOptions faces{db_, identity_call_, config_.facilityId, log_};
    const bool uses_cernere_consent = config_.consentSource == config::ConsentSource::cernere;
    jobs_.push_back(cernere::start_cernere_sync({config_.syncIntervalMs, [this, credentials, faces, uses_cernere_consent] {
        const Turn::Hold hold(turn_);
        cernere::sync_credentials(credentials);
        if (uses_cernere_consent) cernere::sync_face_data(faces);
    }}));
}

/** 起動時に 1 回と日次。書き出しの間も要求に答えられるよう、別の接続で読む (WAL なので書き込みとも並ぶ)。 */
void Service::start_backup() {
    if (config_.backupDir.empty()) {
        log_("[ostiarius] OSTIARIUS_BACKUP_DIR 未設定 → 施設内バックアップは無効 (ホスト故障時は全員再登録になります)");
        return;
    }
    const auto backup = [this] {
        try {
            auto snapshot = store::Store::open(config_.dbPath);
            face::run_face_backup(snapshot, {config_.backupDir, config_.dataDir, kBackupGenerations, log_}, snapshot.now());
        } catch (const std::exception& error) {
            // 媒体が外れているときなど。次の日にまた試す。
            log_(std::string("[ostiarius] バックアップに失敗: ") + error.what());
        }
    };
    jobs_.push_back(std::make_unique<PeriodicJob>(kBackupInterval, backup, PeriodicJob::FirstRun::now));
}

void Service::start_jobs() {
    start_cernere_sync();
    start_backup();
    const auto every = [this](std::chrono::milliseconds interval, std::function<void()> work) {
        jobs_.push_back(std::make_unique<PeriodicJob>(interval, [this, work = std::move(work)] {
            const Turn::Hold hold(turn_);
            work();
        }));
    };
    every(kEventRotationInterval, [this] { db_.rotate_face_events(config_.eventRetentionDays); });
    every(kEnrollmentSweepInterval, [this] { enrollment_.sweep(); });
    if (!config_.aedilisBaseUrl.empty() && !config_.aedilisGatewayToken.empty()) {
        every(kAttendanceRetryInterval, [this] {
            checkin::retry_attendance_outbox(db_, config_.aedilisBaseUrl, config_.aedilisGatewayToken, fetch_);
        });
    }
    if (config_.consentSource == config::ConsentSource::cernere) {
        every(kConsentRetryInterval, [this, client = cernere::ConsentClient(config_.cernereBaseUrl, identity_call_, config_.facilityId, fetch_)] {
            cernere::retry_consent_revocations(db_, client);
        });
    }
}

void Service::listen(portus::EventLoop& loop) {
    const auto port = static_cast<int>(listen_port(config_.port));
    const auto tls = config_.tls.enabled ? portus::TlsServerContext::from_pem(config_.tls.certificate_pem, config_.tls.private_key_pem) : nullptr;
    const auto start = [&](std::shared_ptr<const portus::TlsServerContext> context, int wanted, const std::string& host) {
        servers_.push_back(make_portus_server(loop, *app_, std::move(context)));
        return servers_.back()->listen(wanted, host);
    };
    // TLS を有効にした会場では HTTP へ落ちない。別 port の LAN HTTPS を使うときだけ、従来の port を loopback の HTTP に残す。
    int bound = 0;
    if (lan_https_port_) {
        bound = start(nullptr, port, "127.0.0.1");
        start(tls, static_cast<int>(*lan_https_port_), "0.0.0.0");
    } else {
        bound = start(tls, port, "0.0.0.0");
    }
    log_(std::string("[ostiarius] listening on ") + (config_.tls.enabled && !lan_https_port_ ? "https" : "http") + "://" +
         (lan_https_port_ ? "127.0.0.1" : "0.0.0.0") + ":" + std::to_string(bound));
    log_startup();
    provision_gateway_key();
}

void Service::log_startup() {
    log_("[ostiarius] lanId=" + config_.lanId + " facilityId=" + config_.facilityId);
    log_("[ostiarius] rpId=" + config_.rpId + " pwaOrigin=" + config_.pwaOrigin);
    log_("[ostiarius] cernere=" + config_.cernereBaseUrl);
    log_("[ostiarius] key source=" + std::string(attestation::to_string(key_.source)));
    log_(std::string("[ostiarius] location statement=") +
         (config_.facilityLocation ? "enabled" : "disabled (OSTIARIUS_FACILITY_LAT/LON/RADIUS_M 未設定)"));
    log_("[ostiarius] credentials cached: " + std::to_string(db_.count_credentials()));
    log_(std::string("[ostiarius] mobile-checkin: wifiQr=") + (config_.wifiSsid.empty() ? "off" : "on") +
         " vantanUserEnrichment=" + (link_ || profiles_ ? "on" : "off") + " aedilis=" + (config_.aedilisBaseUrl.empty() ? "(未設定)" : config_.aedilisBaseUrl));
}

/** 公開鍵を Aedilis に登録する。設定が無ければ、運用者が登録できるようにログへ出す。 */
void Service::provision_gateway_key() {
    if (config_.aedilisBaseUrl.empty() || config_.aedilisAdminToken.empty()) {
        log_("[ostiarius] AEDILIS_BASE_URL / AEDILIS_ADMIN_TOKEN 未設定 → 手動 provision");
        log_("[ostiarius] ── gateway public key (PEM) — Aedilis の POST /api/admin/gateways に登録 ──");
        log_(lapilli::text::js_trim(key_.public_key_pem));
        log_("[ostiarius] ──────────────────────────────────────────────────────────────────");
        return;
    }
    log_("[ostiarius] 公開鍵を Aedilis に自己登録します: " + config_.aedilisBaseUrl);
    registration_ = std::jthread([this](const std::stop_token& stop) {
        const Fetch fetch = [this](const std::string& url, const portus::FetchRequest& request) {
            const Turn::Hold hold(turn_);
            return fetch_(url, request);
        };
        checkin::register_gateway_key({config_.aedilisBaseUrl, config_.aedilisAdminToken, config_.lanId, config_.facilityId, key_.public_key_pem, config_.label},
                                      {fetch, log_, [&stop] { return wait_unless_stopped(stop, kRegistrationRetryDelay); }, kRegistrationRetryDelay.count()});
    });
}

void Service::stop(std::function<void()> on_stopped) {
    // 外への HTTP を打ち切る前に止める。途中のチェーンは、失敗ではなく、次の起動で interrupted になる。
    stop_chains();
    cancel_->store(true);
    if (profiles_) profiles_->close();
    if (link_) link_->stop();
    if (servers_.empty()) return on_stopped();
    const auto remaining = std::make_shared<std::size_t>(servers_.size());
    const auto done = std::make_shared<std::function<void()>>(std::move(on_stopped));
    for (auto& server : servers_) {
        server->drain(kDrainTimeoutMs, [remaining, done] {
            if (--*remaining == 0) (*done)();
        });
    }
}

} // namespace ostiarius::server
