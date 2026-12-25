// Domain: lan-http-security
#pragma once
// server/http-security/lan-routes.ts の移植。LAN 向け API の分類表 (どの経路に何を要求するか)。
//
// - sensitive: 秘密か顔データが流れる経路。施設 LAN 内 かつ 転送路が TLS か loopback でなければ断る。
// - request nonce: 状態を変える開始系 (POST)。サーバ発行の一回限り nonce を必須にする。
// - rate limited: 開始・照合系 (POST)。顔フレームは対象外。
//
// path は Hono の c.req.path と同じもの (パーセントデコード済みの pathname) を渡す。

#include <string_view>

namespace ostiarius::http_security {

bool is_sensitive_route(std::string_view path);
bool requires_request_nonce(std::string_view method, std::string_view path);
bool is_rate_limited_route(std::string_view method, std::string_view path);

} // namespace ostiarius::http_security
