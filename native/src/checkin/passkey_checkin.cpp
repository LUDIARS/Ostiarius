// Domain: checkin-verification
#include "checkin/passkey_checkin.hpp"

#include <utility>

#include "lapilli/crypto.hpp"
#include "webauthn/assertion.hpp"
#include "webauthn/base64.hpp"

namespace ostiarius::checkin {
namespace {

using lapilli::Json;

constexpr int kAuthenticationTimeoutMs = 60'000;

JsonResponse error(int status, const char* error, const char* code = nullptr) {
    Json body = Json::object();
    body["error"] = error;
    if (code) body["code"] = code;
    return {status, std::move(body)};
}

/** 保存してある transports。JSON 配列でないか空なら載せない。 */
std::optional<Json> parse_transports(const std::string& text) {
    auto value = lapilli::json::try_parse(text);
    if (!value || !value->is_array() || value->empty()) return std::nullopt;
    return value;
}

std::optional<std::string> string_member(const Json& object, const char* key) {
    if (!object.is_object()) return std::nullopt;
    const auto it = object.find(key);
    if (it == object.end() || !it->is_string()) return std::nullopt;
    return it->get<std::string>();
}

/** clientDataJSON の challenge。検証はまだしない (どの challenge を消費するかを決めるだけ)。 */
std::optional<std::string> parse_challenge(const Json& assertion) {
    const auto encoded = string_member(assertion, "clientDataJSON");
    if (!encoded) return std::nullopt;
    const auto data = webauthn::parse_client_data(webauthn::node_base64_decode(*encoded));
    if (!data) return std::nullopt;
    auto challenge = string_member(*data, "challenge");
    if (!challenge || challenge->empty()) return std::nullopt;
    return challenge;
}

} // namespace

Json AttendanceDelivery::to_json() const {
    Json out = Json::object();
    if (recorded) {
        out["status"] = "recorded";
        out["attendanceId"] = attendance_id;
        out["matchedReservation"] = matched_reservation ? Json(*matched_reservation) : Json(nullptr);
    } else {
        out["status"] = "failed";
        out["code"] = code;
    }
    return out;
}

PasskeyCheckinService::PasskeyCheckinService(PasskeyCheckinDeps deps, Notify on_issued, Notify on_verified)
    : deps_(std::move(deps)), on_issued_(std::move(on_issued)), on_verified_(std::move(on_verified)) {}

JsonResponse PasskeyCheckinService::begin(const std::optional<std::string>& session_id, bool prefer_hybrid) {
    deps_.challenges.sweep();
    sweep_session_bindings();
    const auto credentials = deps_.db.list_credentials();
    if (credentials.empty()) return error(409, "no_credentials", "passkey 未同期");

    Json allowed = Json::array();
    for (const auto& credential : credentials) {
        if (!webauthn::is_base64url(credential.credential_id)) {
            throw CredentialIdError("allowCredential id is not a valid base64url string");
        }
        Json entry = Json::object();
        entry["id"] = webauthn::trim_padding(credential.credential_id);
        if (prefer_hybrid) {
            entry["transports"] = Json::array({"hybrid"});
        } else if (auto transports = parse_transports(credential.transports)) {
            entry["transports"] = std::move(*transports);
        }
        entry["type"] = "public-key";
        allowed.push_back(std::move(entry));
    }
    const std::string challenge = lapilli::crypto::base64url_encode(lapilli::crypto::random_bytes(32));
    Json options = Json::object();
    options["rpId"] = deps_.rp_id;
    options["challenge"] = challenge;
    options["allowCredentials"] = std::move(allowed);
    options["timeout"] = kAuthenticationTimeoutMs;
    options["userVerification"] = "required";
    if (prefer_hybrid) options["hints"] = Json::array({"hybrid"});

    const std::int64_t expires_at = deps_.challenges.put(challenge);
    if (session_id && !session_id->empty()) {
        std::lock_guard lock(mutex_);
        session_by_challenge_.insert_or_assign(challenge, SessionBinding{*session_id, expires_at});
    }
    return {200, std::move(options)};
}

std::variant<VerifiedAssertion, JsonResponse> PasskeyCheckinService::verify_assertion(const std::optional<Json>& body) {
    const Json* response = nullptr;
    if (body && body->is_object()) {
        if (const auto it = body->find("response"); it != body->end()) response = &*it;
    }
    const auto id = response ? string_member(*response, "id") : std::nullopt;
    if (!id) return error(400, "bad_request", "response required");

    const auto assertion = response->find("response");
    const auto signature = assertion == response->end() ? std::nullopt : string_member(*assertion, "signature");
    if (!signature || !webauthn::is_canonical_base64url(*signature)) return error(401, "assertion_failed");

    const auto credential = deps_.db.get_credential(*id);
    if (!credential) return error(401, "unknown_credential", "passkey 未登録/未同期");
    const auto challenge = parse_challenge(*assertion);
    if (!challenge) return error(400, "bad_request", "clientDataJSON invalid");

    // challenge は検証の成否にかかわらず 1 回で使い切る。
    auto session_id = take_session_id(*challenge);
    if (!deps_.challenges.consume(*challenge)) return error(400, "challenge_expired", "challenge missing/expired");

    const auto result = webauthn::verify_assertion(*response, {*challenge, deps_.pwa_origin, deps_.rp_id},
                                                   {webauthn::node_base64_decode(credential->public_key), credential->counter});
    if (!result.ok()) return error(401, "assertion_failed");
    // 後退や据え置きの counter は上の検証が拒否している。両方 0 (counter を持たない passkey) のときだけ書かない。
    if (result.new_counter > credential->counter) {
        deps_.db.update_credential_counter(credential->credential_id, result.new_counter);
    }
    return VerifiedAssertion{credential->user_id, *challenge, std::move(session_id)};
}

std::string PasskeyCheckinService::issue_attestation(const VerifiedAssertion& verified) {
    attestation::SignableAttestation payload;
    payload.sub = verified.user_id;
    payload.placeId = deps_.facility_id;
    payload.lanId = deps_.lan_id;
    payload.nonce = verified.challenge;
    payload.issuedAt = deps_.now();
    payload.method = "passkey";
    payload.assurance = "medium";
    payload.purpose = "attendance";
    auto token = attestation::sign_attestation(payload, deps_.private_key);
    deps_.db.record_verification_issued("passkey", verified.user_id, verified.session_id);
    return token;
}

std::optional<AttendanceDelivery> PasskeyCheckinService::send_attendance(const std::string& attestation) const {
    if (!deps_.send_attendance) return std::nullopt;
    return deps_.send_attendance(attestation);
}

JsonResponse PasskeyCheckinService::finish(const std::optional<Json>& body, const std::optional<std::string>& expected_session_id,
                                           const std::function<bool()>& session_active) {
    auto outcome = verify_assertion(body);
    if (auto* rejected = std::get_if<JsonResponse>(&outcome)) return std::move(*rejected);
    const auto& verified = std::get<VerifiedAssertion>(outcome);
    if (expected_session_id && verified.session_id != expected_session_id) return error(400, "challenge_mismatch");
    if (session_active && !session_active()) return error(410, "session_closed");

    const std::string token = issue_attestation(verified);

    std::optional<Json> attendance;
    if (const auto delivery = send_attendance(token)) {
        attendance = delivery->to_json();
        if (!delivery->recorded) {
            Json failed = Json::object();
            failed["ok"] = false;
            failed["error"] = "出席記録を確認できませんでした。管理者に確認してください。";
            failed["attendance"] = std::move(*attendance);
            return {502, std::move(failed)};
        }
    }
    if (verified.session_id && !verified.session_id->empty() && on_issued_) on_issued_(*verified.session_id);
    if (on_verified_) on_verified_(verified.user_id);
    Json out = Json::object();
    out["ok"] = true;
    out["attestation"] = token;
    if (attendance) out["attendance"] = std::move(*attendance);
    out["method"] = "passkey";
    out["assurance"] = "medium";
    return {200, std::move(out)};
}

std::optional<std::string> PasskeyCheckinService::take_session_id(const std::string& challenge) {
    std::lock_guard lock(mutex_);
    const auto it = session_by_challenge_.find(challenge);
    if (it == session_by_challenge_.end()) return std::nullopt;
    SessionBinding binding = std::move(it->second);
    session_by_challenge_.erase(it);
    if (binding.expires_at <= deps_.now()) return std::nullopt;
    return std::move(binding.session_id);
}

void PasskeyCheckinService::sweep_session_bindings() {
    const std::int64_t now = deps_.now();
    std::lock_guard lock(mutex_);
    std::erase_if(session_by_challenge_, [now](const auto& entry) { return entry.second.expires_at <= now; });
}

} // namespace ostiarius::checkin
