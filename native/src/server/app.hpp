// Domain: native-runtime
#pragma once
// server/http-security/install.ts と index.ts の app 組み立ての移植。要求の守りと経路の照合を持つ。
//
// 守りの順序には意味がある (install.ts と同じ):
//   1. 防御ヘッダ (最外周。拒否応答にも付ける)
//   2. Host 許可リスト (421)  3. Origin 許可リスト (403 / preflight 204)  4. レート制限 (429)
//   5. 機微経路のガード (403)  6. 要求 nonce (400 / 409。ここまで通った要求だけが nonce を消費する)
// 1〜6 は `admit` でヘッダ部だけを見て決める (Node 版と同じく、断る要求の本文は読まない)。
// 通った要求は `handle` が経路のハンドラへ渡す。

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "http_security/host_allowlist.hpp"
#include "http_security/nonce.hpp"
#include "http_security/rate_limit.hpp"
#include "http_security/transport.hpp"
#include "server/message.hpp"
#include "server/request_target.hpp"
#include "server/router.hpp"
#include "server/turn.hpp"

namespace ostiarius::server {


/** この接頭辞の下だけ、許可する origin を変える。 */
struct OriginScope {
    std::string path_prefix;
    std::vector<std::string> origins;
    /**
     * 利用者端末が Cernere の画面から施設 LAN の Os へ送る API (現地確認 MFA・会場登録) なら、許すメソッド。
     * 接頭辞の下の全部の要求に CORS を付け、preflight で Private Network Access も許す。空なら既定の CORS。
     */
    std::string lan_api_methods;
};

struct AppOptions {
    /** どの scope にも入らない path の CORS allowlist (PWA の origin)。 */
    std::vector<std::string> cors_origins;
    /** 最初に接頭辞が一致した scope の allowlist を使う。 */
    std::vector<OriginScope> cors_scopes;
    std::function<http_security::AllowedHosts()> allowed_hosts;
    http_security::RateLimitPolicy rate_limit = http_security::kDefaultRateLimit;
    http_security::Clock now = http_security::system_now_ms;
    /** ハンドラの例外の知らせ先 (応答は 500 固定)。 */
    std::function<void(std::string_view method, std::string_view path, std::string_view what)> on_error;
};

/** 接続の事実 (transport.ts の transportOf が見るもの)。 */
http_security::TransportFacts transport_facts(const Request& request);

class App {
public:
    /** admit が通した要求。handle へそのまま渡す。 */
    struct Admitted {
        RequestTarget target;
        std::string script_nonce;
        /** 応答に付ける Access-Control-Allow-Origin。 */
        std::optional<std::string> cors_origin;
    };

    /** 許可リストにワイルドカードや origin でない値があれば OriginAllowlistError (起動を止める)。 */
    App(Turn& turn, AppOptions options);

    Router& router() noexcept { return router_; }

    /** ヘッダ部だけを見て通すか決める (request.body は見ない)。実行権は要らない。 */
    std::variant<Admitted, Response> admit(const Request& request);
    /** 経路のハンドラを実行権を持って動かす。無ければ 404 not_found。 */
    Response handle(const Request& request, const Admitted& admitted);
    /** 本文を読む前に断る応答 (413 など) に、通った要求と同じヘッダを付ける。 */
    Response refuse(Response response, const Admitted& admitted) const;

    /** admit と handle を続けて行う (テスト用)。 */
    Response run(const Request& request);

private:
    Response dispatch(const Request& request, const Admitted& admitted);
    std::optional<Response> check_origin(const Request& request, const std::string& path,
                                         std::optional<std::string>& cors_origin) const;
    /** path が LAN API の scope に入るならその scope。 */
    const OriginScope* lan_api_scope(std::string_view path) const;
    std::optional<Response> check_route(const Request& request, const std::string& path);

    Turn& turn_;
    AppOptions options_;
    Router router_;
    http_security::RateLimiter limiter_;
    http_security::RequestNonceStore nonces_;
};

} // namespace ostiarius::server
