// Domain: onsite-mfa
#pragma once
// 現地確認 MFA と会場登録の端末向け API が受ける nonce (http-security/private-network-access.ts の CERNERE_NONCE_PATTERN)。

#include <optional>
#include <string>

#include "server/message.hpp"

namespace ostiarius::routes {

/** 本文の nonce。Cernere が発行する 32 バイトの base64url (43 文字) でなければ nullopt。ほかの欄は読まない。 */
std::optional<std::string> cernere_nonce(const server::Request& request);

} // namespace ostiarius::routes
