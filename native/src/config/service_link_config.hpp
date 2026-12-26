// Domain: service-link
#pragma once
// Cernere との、サービスどうしの接続の設定。鍵を置いたときだけ使い、置かなければ今までどおり HTTP で頼む。

#include <optional>
#include <string>

#include "config/env.hpp"

namespace ostiarius::config {

struct ServiceLinkConfig {
    /** Cernere の登録の storage_slug。接続で名乗る名前。 */
    std::string service;
    /** この会場機だけが持つ Ed25519 の秘密鍵。公開鍵を Cernere に登録しておく。 */
    std::string private_key_pem;
    /** Cernere が起動の記録に出す、自分の公開鍵の指紋。 */
    std::string cernere_key_sha256;
    /** 別の PC の Cernere (wss://host:port)。空なら同じ PC。 */
    std::string cernere_url;
};

/** 鍵が無ければ nullopt。ほかの値が足りない、形が違うときは ConfigError (起動しない)。 */
std::optional<ServiceLinkConfig> resolve_service_link_config(const Env& env, bool has_project_credentials);

} // namespace ostiarius::config
