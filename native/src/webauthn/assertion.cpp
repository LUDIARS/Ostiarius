// Domain: checkin-verification
#include "webauthn/assertion.hpp"

#include <algorithm>
#include <array>
#include <optional>

#include "lapilli/crypto.hpp"
#include "webauthn/authenticator_data.hpp"
#include "webauthn/base64.hpp"
#include "webauthn/cose.hpp"

namespace ostiarius::webauthn {
namespace {

using lapilli::Json;

/** object の項目。無ければ nullptr (JavaScript の undefined)。 */
const Json* member(const Json& object, const char* key) {
    if (!object.is_object()) return nullptr;
    const auto it = object.find(key);
    return it == object.end() ? nullptr : &*it;
}

const std::string* text_member(const Json& object, const char* key) {
    const Json* value = member(object, key);
    return value && value->is_string() ? value->get_ptr<const std::string*>() : nullptr;
}

/** JavaScript の真偽 (undefined・null・false・0・"" が偽)。 */
bool truthy(const Json* value) {
    if (!value || value->is_null()) return false;
    if (value->is_boolean()) return value->get<bool>();
    if (value->is_number()) return value->get<double>() != 0;
    if (value->is_string()) return !value->get_ptr<const std::string*>()->empty();
    return true;
}

std::optional<Json> decode_client_data(const std::string& encoded) {
    const std::string raw = hexagon_base64url_decode(encoded);
    // TextDecoder と同じく先頭の BOM を落とし、壊れた UTF-8 は U+FFFD にしてから JSON として読む。
    std::string_view text = raw;
    if (text.starts_with("\xEF\xBB\xBF")) text.remove_prefix(3);
    auto parsed = parse_client_data(text);
    if (!parsed || parsed->is_null()) return std::nullopt;
    return parsed;
}

bool equals(const Json& object, const char* key, std::string_view expected) {
    const std::string* value = text_member(object, key);
    return value && *value == expected;
}

bool valid_token_binding(const Json& binding) {
    static constexpr std::array<std::string_view, 3> kStatuses = {"present", "supported", "notSupported"};
    const std::string* status = text_member(binding, "status");
    return status && std::find(kStatuses.begin(), kStatuses.end(), *status) != kStatuses.end();
}

AssertionResult fail(AssertionFailure reason) { return {reason, 0}; }

} // namespace

std::string_view to_string(AssertionFailure value) noexcept {
    switch (value) {
    case AssertionFailure::none: return "none";
    case AssertionFailure::credential_id: return "credential_id";
    case AssertionFailure::credential_type: return "credential_type";
    case AssertionFailure::client_data: return "client_data";
    case AssertionFailure::ceremony_type: return "ceremony_type";
    case AssertionFailure::challenge: return "challenge";
    case AssertionFailure::origin: return "origin";
    case AssertionFailure::encoding: return "encoding";
    case AssertionFailure::token_binding: return "token_binding";
    case AssertionFailure::authenticator_data: return "authenticator_data";
    case AssertionFailure::rp_id: return "rp_id";
    case AssertionFailure::user_presence: return "user_presence";
    case AssertionFailure::user_verification: return "user_verification";
    case AssertionFailure::counter: return "counter";
    case AssertionFailure::backup_flags: return "backup_flags";
    case AssertionFailure::public_key: return "public_key";
    case AssertionFailure::signature: return "signature";
    }
    return "unknown";
}

// 確かめる順番は verifyAuthenticationResponse と同じ (理由まで Node 版と突き合わせるため)。
AssertionResult verify_assertion(const Json& response, const AssertionExpectation& expected, const StoredCredential& credential) {
    const Json* id = member(response, "id");
    const Json* raw_id = member(response, "rawId");
    if (!truthy(id) || !raw_id || !id->is_string() || *id != *raw_id) return fail(AssertionFailure::credential_id);
    if (!equals(response, "type", "public-key")) return fail(AssertionFailure::credential_type);

    const Json* assertion = member(response, "response");
    const std::string* client_data_text = assertion ? text_member(*assertion, "clientDataJSON") : nullptr;
    if (!client_data_text) return fail(AssertionFailure::client_data);
    const auto client_data = decode_client_data(*client_data_text);
    if (!client_data) return fail(AssertionFailure::client_data);
    if (!equals(*client_data, "type", "webauthn.get")) return fail(AssertionFailure::ceremony_type);
    if (!equals(*client_data, "challenge", expected.challenge)) return fail(AssertionFailure::challenge);
    if (!equals(*client_data, "origin", expected.origin)) return fail(AssertionFailure::origin);

    const std::string* authenticator_text = text_member(*assertion, "authenticatorData");
    const std::string* signature_text = text_member(*assertion, "signature");
    if (!authenticator_text || !is_base64url(*authenticator_text) || !signature_text || !is_base64url(*signature_text)) {
        return fail(AssertionFailure::encoding);
    }
    if (const Json* user_handle = member(*assertion, "userHandle"); truthy(user_handle) && !user_handle->is_string()) {
        return fail(AssertionFailure::encoding);
    }
    if (const Json* binding = member(*client_data, "tokenBinding"); truthy(binding) && !valid_token_binding(*binding)) {
        return fail(AssertionFailure::token_binding);
    }

    const std::string authenticator_bytes = hexagon_base64url_decode(*authenticator_text);
    AuthenticatorData data;
    try {
        data = parse_authenticator_data(authenticator_bytes);
    } catch (const AuthenticatorDataError&) {
        return fail(AssertionFailure::authenticator_data);
    }
    if (data.rp_id_hash != lapilli::crypto::sha256_raw(expected.rp_id)) return fail(AssertionFailure::rp_id);
    if (!data.user_present) return fail(AssertionFailure::user_presence);
    if (!data.user_verified) return fail(AssertionFailure::user_verification);
    if ((data.counter > 0 || credential.counter > 0) && static_cast<std::int64_t>(data.counter) <= credential.counter) {
        return fail(AssertionFailure::counter);
    }
    if (data.backed_up && !data.backup_eligible) return fail(AssertionFailure::backup_flags);

    const std::string signed_data =
        authenticator_bytes + lapilli::crypto::sha256_raw(hexagon_base64url_decode(*client_data_text));
    try {
        if (!verify_cose_signature(credential.public_key, signed_data, hexagon_base64url_decode(*signature_text))) {
            return fail(AssertionFailure::signature);
        }
    } catch (const CoseError&) {
        return fail(AssertionFailure::public_key);
    }
    return {AssertionFailure::none, data.counter};
}

} // namespace ostiarius::webauthn
