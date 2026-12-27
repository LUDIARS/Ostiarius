// Domain: native-runtime
#pragma once
// 経路表。Hono の Router と同じ照合 (末尾スラッシュを区別・`:name` は 1 区切り・HEAD は GET で受ける) だけを持つ。
// 接頭辞をまたぐ middleware は使わず、経路ごとの検査はハンドラの先頭に書く。

#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "server/message.hpp"

namespace ostiarius::server {

/** 1 要求の文脈。 */
struct Context {
    const Request& request;
    /** c.req.path */
    const std::string& path;
    const std::string& query;
    /** この要求の CSP nonce (HTML の `<script nonce>` と応答ヘッダで同じ値)。 */
    const std::string& script_nonce;
    /** `:name` の値 (復号済み)。 */
    std::map<std::string, std::string, std::less<>> params;

    const std::string& param(std::string_view name) const;
};

using Handler = std::function<Response(Context&)>;

class Router {
public:
    /** pattern は `/kiosk/mfa/:sessionId/face/frame` の形。先に足したものが勝つ。 */
    void add(std::string method, std::string_view pattern, Handler handler);
    void get(std::string_view pattern, Handler handler) { add("GET", pattern, std::move(handler)); }
    void post(std::string_view pattern, Handler handler) { add("POST", pattern, std::move(handler)); }

    /** 一致した経路のハンドラ。params を埋める。無ければ nullptr。 */
    const Handler* match(std::string_view method, std::string_view path,
                         std::map<std::string, std::string, std::less<>>& params) const;

private:
    struct Route {
        std::string method;
        std::vector<std::string> segments;
        Handler handler;
    };
    std::vector<Route> routes_;
};

} // namespace ostiarius::server
