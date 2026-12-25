// Domain: aedilis-registration
#pragma once
// server/aedilis-register.ts の移植。この gateway の公開鍵を Aedilis に自己登録する (CONTRACTS §4)。
// 同じ場所・同じ鍵で登録済みなら何もしない。やるかどうか (接続先と管理 token がそろっているか) は呼び出し側が決める。

#include <functional>
#include <string>

#include "server/fetch.hpp"

namespace ostiarius::checkin {

struct GatewayRegistration {
    /** 末尾スラッシュ無し。 */
    std::string base_url;
    std::string admin_token;
    std::string lan_id;
    std::string facility_id;
    std::string public_key_pem;
    std::string label;
    /** 初回を含む。 */
    int max_attempts = 4;
};

struct RegistrationHooks {
    /** 実行権の取り方も含めて呼び出し側が用意する。 */
    server::Fetch fetch;
    std::function<void(const std::string& line)> log;
    /** 次の試みまで待つ。false なら続けない (停止中)。 */
    std::function<bool()> wait;
    /** ログに出す待ち時間 (ms)。 */
    long long retry_delay_ms = 0;
};

/** 登録できたか、登録済みなら true。4xx は設定の誤りなので繰り返さない。例外は投げない。 */
bool register_gateway_key(const GatewayRegistration& registration, const RegistrationHooks& hooks);

} // namespace ostiarius::checkin
