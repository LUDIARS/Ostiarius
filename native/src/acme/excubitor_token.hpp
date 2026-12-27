// Domain: tls-acme-dns01
#pragma once
// server/acme/excubitor-token.ts の移植。Cloudflare の API token を、環境変数か Excubitor の secret-agent から受け取る。
// Vault を自分で開くことも、別のサービスに聞き直すこともしない。

#include <string>

#include "config/env.hpp"
#include "server/fetch.hpp"

namespace ostiarius::acme {

/** 受け取れなければ std::runtime_error。文言に token を入れない。 */
std::string resolve_cloudflare_token(const config::Env& env, const server::Fetch& fetch);

} // namespace ostiarius::acme
