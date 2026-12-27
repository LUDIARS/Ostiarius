// Domain: gateway-bootstrap
#pragma once
// server/index.ts の移植 (組み立て・起動・停止)。設定から部品を作り、経路を足し、待ち受ける。
// 部品の寿命はこの型が持つ (宣言の順に作り、逆順に片付ける)。

#include <atomic>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "attestation/key_store.hpp"
#include "cernere/identity_call.hpp"
#include "cernere/profile_client.hpp"
#include "cernere/service_token.hpp"
#include "chain/screen_chains.hpp"
#include "checkin/automatic_attendance.hpp"
#include "checkin/passkey_checkin.hpp"
#include "cocoiru/session_store.hpp"
#include "config/config.hpp"
#include "face/enrollment_session.hpp"
#include "face/local_key.hpp"
#include "face/staff_session.hpp"
#include "face/verification_flow.hpp"
#include "http_security/nonce.hpp"
#include "kiosk/authorization.hpp"
#include "kiosk/identity_sessions.hpp"
#include "onsite_mfa/session_store.hpp"
#include "portus/event_loop.hpp"
#include "portus/http.hpp"
#include "routes/kiosk_routes.hpp"
#include "server/app.hpp"
#include "server/fetch.hpp"
#include "server/periodic.hpp"
#include "server/turn.hpp"
#include "store/db.hpp"
#include "venue_registration/issue.hpp"
#include "wire/service_link.hpp"

namespace ostiarius::server {

/** 運用者向けの 1 行を書く。複数スレッドから呼ばれる。 */
using LogLine = std::function<void(const std::string& line)>;

// Thread-safety: listen と stop はループのスレッドだけが呼ぶ (stop は 1 回)。要求と定期処理は Turn で 1 つずつ動く。
class Service {
public:
    /** 設定が不正・DB や鍵を開けなければ例外 (起動しない)。 */
    Service(config::OstiariusConfig config, const config::Env& env, LogLine log);
    ~Service();
    Service(const Service&) = delete;
    Service& operator=(const Service&) = delete;

    /** 待ち受けを始める。ループは呼び出し側が回す。 */
    void listen(portus::EventLoop& loop);
    /** 受けた要求に応答を返し切ってから on_stopped を呼ぶ。外への HTTP は打ち切る。ループのスレッドで呼ぶ。 */
    void stop(std::function<void()> on_stopped);

private:
    void connect_cernere();
    void add_status_routes();
    void add_routes();
    void add_identity_routes(const checkin::AttendanceSender& send_attendance);
    void add_lan_api_routes();
    void add_venue_lan_routes();
    void stop_chains();
    void start_jobs();
    void start_cernere_sync();
    void start_backup();
    void provision_gateway_key();
    void log_startup();

    config::OstiariusConfig config_;
    std::string version_;
    LogLine log_;
    std::optional<checkin::AutomaticAttendanceConfig> automatic_attendance_;
    std::optional<std::int64_t> lan_https_port_;
    /** 起動時の LAN DNS の更新の結果。資源 (DB・待ち受け) より先に済ませる。 */
    std::string startup_lan_dns_;
    std::optional<cocoiru::NativeConfig> cocoiru_config_;
    std::shared_ptr<std::atomic<bool>> cancel_ = std::make_shared<std::atomic<bool>>(false);
    Turn turn_;
    Fetch fetch_;
    store::Store db_;
    attestation::GatewayKeyPair key_;
    http_security::ChallengeStore challenges_;
    http_security::ChallengeStore proximity_challenges_;
    kiosk::Authorization kiosk_authorization_;
    kiosk::IdentitySessionStore identity_sessions_;
    checkin::PasskeyCheckinService checkin_passkey_;
    checkin::PasskeyCheckinService identity_passkey_;
    checkin::PasskeyCheckinService proximity_passkey_;
    /** 職員の確認と現地確認 MFA。出席は送らない。 */
    checkin::PasskeyCheckinService staff_passkey_;
    checkin::PasskeyCheckinService mfa_passkey_;
    routes::BusySessions busy_proximity_;
    face::LocalFaceKeys face_keys_;
    face::SidecarClient sidecar_;
    face::StaffSessionStore staff_sessions_;
    face::EnrollmentSessionStore enrollment_;
    face::FaceVerificationFlow face_flow_;
    cernere::ServiceTokenProvider service_token_;
    /** 鍵を置いた会場だけ。 */
    std::unique_ptr<wire::ServiceLink> link_;
    /** Cernere への同期と撤回。link_ があればその接続、無ければ HTTP。 */
    cernere::IdentityCall identity_call_;
    /** project の資格情報があり、link_ を使わない会場だけ。 */
    std::unique_ptr<cernere::ProfileClient> profiles_;
    onsite_mfa::SessionStore onsite_mfa_sessions_;
    venue_registration::NonceLedger venue_registration_nonces_;
    /** Cocoiru を使う会場だけ。 */
    std::unique_ptr<cernere::Composite> cocoiru_authority_;
    std::unique_ptr<cocoiru::SessionStore> cocoiru_sessions_;
    /** 仕事が上の部品を使うので、それらより後に置く。 */
    std::unique_ptr<chain::ScreenChains> staff_chains_;
    /** ログイン前の画面が始める分。数の上限を職員の操作と分ける。 */
    std::unique_ptr<chain::ScreenChains> guest_chains_;
    std::unique_ptr<App> app_;
    std::vector<std::unique_ptr<PeriodicJob>> jobs_;
    std::jthread registration_;
    std::vector<std::unique_ptr<portus::HttpServer>> servers_;
};

} // namespace ostiarius::server
