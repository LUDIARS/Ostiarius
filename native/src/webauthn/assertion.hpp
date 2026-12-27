// Domain: checkin-verification
#pragma once
// passkey assertion の検証。@simplewebauthn/server 13.3.2 の verifyAuthenticationResponse を
// Ostiarius が使う引数 (origin・RP ID は 1 つ、requireUserVerification: true) に絞って移したもの。

#include <cstdint>
#include <string>
#include <string_view>

#include "lapilli/json.hpp"

namespace ostiarius::webauthn {

/** 拒否した理由 (ログと突き合わせ用。HTTP の応答には出さず、どれも assertion_failed になる)。 */
enum class AssertionFailure {
    none,
    credential_id,       // id が空、または rawId と違う
    credential_type,     // type が "public-key" でない
    client_data,         // clientDataJSON が文字列でない・JSON として読めない
    ceremony_type,       // clientDataJSON.type が "webauthn.get" でない
    challenge,
    origin,
    encoding,            // authenticatorData / signature / userHandle の型か符号
    token_binding,
    authenticator_data,  // authenticatorData が壊れている
    rp_id,
    user_presence,
    user_verification,
    counter,             // 保存値から進んでいない (複製の疑い)
    backup_flags,        // BE=0 で BS=1
    public_key,          // 保存してある公開鍵が読めない・対応外
    signature,
};
std::string_view to_string(AssertionFailure value) noexcept;

struct AssertionExpectation {
    std::string challenge;
    std::string origin;
    std::string rp_id;
};

struct StoredCredential {
    /** COSE_Key の生バイト。 */
    std::string public_key;
    std::int64_t counter = 0;
};

struct AssertionResult {
    AssertionFailure failure = AssertionFailure::none;
    std::uint32_t new_counter = 0;
    bool ok() const noexcept { return failure == AssertionFailure::none; }
};

/** response はブラウザが返した AuthenticationResponseJSON。形が崩れていても例外にせず失敗を返す。 */
AssertionResult verify_assertion(const lapilli::Json& response, const AssertionExpectation& expected,
                                 const StoredCredential& credential);

} // namespace ostiarius::webauthn
