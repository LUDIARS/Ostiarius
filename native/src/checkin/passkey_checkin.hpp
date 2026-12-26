// Domain: checkin-verification
#pragma once
// server/passkey-checkin.ts の移植 (WebAuthn の begin / finish)。HTTP には触れず、状態コードと JSON 本文を返す。
// 経路 (/checkin/*・/identity/passkey/*・/kiosk/mfa/:id/passkey/*) への組み込みは段4。

#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <variant>

#include "attestation/attestation.hpp"
#include "http_security/nonce.hpp"
#include "lapilli/json.hpp"
#include "store/db.hpp"

namespace ostiarius::checkin {

/** 出席の送信結果 (server/attendance-delivery.ts の AttendanceDelivery)。送信そのものは段5。 */
struct AttendanceDelivery {
    bool recorded = false;
    /** recorded のときだけ。 */
    std::string attendance_id;
    std::optional<std::string> matched_reservation;
    /** failed のときだけ。 */
    std::string code;

    lapilli::Json to_json() const;
};
using AttendanceSender = std::function<AttendanceDelivery(const std::string& attestation)>;

struct JsonResponse {
    int status = 200;
    lapilli::Json body;
};

struct PasskeyCheckinDeps {
    store::Store& db;
    http_security::ChallengeStore& challenges;
    std::string lan_id;
    std::string facility_id;
    std::string rp_id;
    std::string pwa_origin;
    attestation::GatewayKey private_key;
    /** 無ければ送らず、応答に attendance を載せない。 */
    AttendanceSender send_attendance;
    http_security::Clock now = http_security::system_now_ms;
};

/** assertion で確定した本人と、検証に使った challenge / kiosk セッション。 */
struct VerifiedAssertion {
    std::string user_id;
    std::string challenge;
    std::optional<std::string> session_id;
};

/** 同期した credential_id が base64url でない (Node 版は generateAuthenticationOptions が throw して 500)。 */
class CredentialIdError : public std::runtime_error {
public:
    explicit CredentialIdError(const std::string& what) : std::runtime_error(what) {}
};

// Thread-safety: thread-safe (deps の db と challenges も内部で直列化している)。
class PasskeyCheckinService {
public:
    using Notify = std::function<void(const std::string&)>;

    explicit PasskeyCheckinService(PasskeyCheckinDeps deps, Notify on_issued = {}, Notify on_verified = {});

    /** navigator.credentials.get() の options。challenge を発行し、session_id があれば結び付ける。 */
    JsonResponse begin(const std::optional<std::string>& session_id = std::nullopt, bool prefer_hybrid = false);

    /**
     * assertion を同期済み公開鍵だけで検証し、本人を確定する。attestation の署名・送信はしない。
     * body は要求の JSON 本文 (読めなければ nullopt)。
     */
    std::variant<VerifiedAssertion, JsonResponse> verify_assertion(const std::optional<lapilli::Json>& body);

    /** 確かめた本人の、出席用の attestation を署名し、記録する。送らない。 */
    std::string issue_attestation(const VerifiedAssertion& verified);
    /** issue_attestation の値を送る。送り先の無い組み立てでは nullopt。 */
    std::optional<AttendanceDelivery> send_attendance(const std::string& attestation) const;

    /** verify_assertion に続けて出席用の attestation を署名し、記録・送信する。 */
    JsonResponse finish(const std::optional<lapilli::Json>& body,
                        const std::optional<std::string>& expected_session_id = std::nullopt,
                        const std::function<bool()>& session_active = {});

private:
    struct SessionBinding {
        std::string session_id;
        std::int64_t expires_at = 0;
    };
    std::optional<std::string> take_session_id(const std::string& challenge);
    void sweep_session_bindings();

    PasskeyCheckinDeps deps_;
    Notify on_issued_;
    Notify on_verified_;
    std::mutex mutex_;
    std::unordered_map<std::string, SessionBinding> session_by_challenge_;
};

} // namespace ostiarius::checkin
