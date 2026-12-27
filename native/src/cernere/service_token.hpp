// Domain: cernere-integration
#pragma once
// server/cernere-service-token.ts の移植。Cernere の service Bearer を配る。
// project client credential から取った token (TTL 60 分) を、期限が来る前に取り直す。

#include <functional>
#include <stdexcept>
#include <string>

#include "http_security/nonce.hpp"
#include "server/fetch.hpp"
#include "server/turn.hpp"

namespace ostiarius::cernere {

class ServiceTokenError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

/** 呼ぶたびに今有効な Bearer を返す。取れなければ ServiceTokenError か portus::FetchError。実行権を持って呼ぶ。 */
using ServiceTokenProvider = std::function<std::string()>;

struct ServiceTokenOptions {
    std::string cernere_base_url;
    std::string client_id;
    std::string client_secret;
};

/** 同時に呼ばれても login は 1 回で済ませる (Cernere は client_id ごとに 10 回 / 5 分で止める)。 */
ServiceTokenProvider make_service_token_provider(ServiceTokenOptions options, server::Fetch fetch, server::Turn& turn,
                                                 http_security::Clock now = http_security::system_now_ms);

/** 手で発行した固定 token (運用者の一時確認用)。 */
ServiceTokenProvider static_service_token_provider(std::string token);

} // namespace ostiarius::cernere
