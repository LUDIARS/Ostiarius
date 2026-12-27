// Domain: checkin-verification
#pragma once
// authenticatorData (WebAuthn §6.1) の読み取り。@simplewebauthn/server 13.3.2 の parseAuthenticatorData と同じ受理・拒否。

#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>

namespace ostiarius::webauthn {

struct AuthenticatorData {
    std::string rp_id_hash;  // 32 byte
    bool user_present = false;
    bool user_verified = false;
    bool backup_eligible = false;
    bool backed_up = false;
    std::uint32_t counter = 0;
};

class AuthenticatorDataError : public std::runtime_error {
public:
    explicit AuthenticatorDataError(const std::string& what) : std::runtime_error(what) {}
};

/** 短すぎる・余りがある・公開鍵や拡張の CBOR が壊れているものは AuthenticatorDataError。 */
AuthenticatorData parse_authenticator_data(std::string_view data);

} // namespace ostiarius::webauthn
