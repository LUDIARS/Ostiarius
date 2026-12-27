// Domain: native-runtime
#pragma once
// 要求行のターゲットを Node 版と同じパスとして読む。
//   1. @hono/node-server: `new URL()` で正規化する (ドットの区切りの解決・`#` 以降の切り捨て)。`\` は 400。
//   2. Hono の getPath: パーセント復号する (decodeURI。`%25` と予約文字は残す)。
//   3. c.req.param: 取り出した区切りをもう一度 decodeURIComponent する。
// 守り (経路表・レート制限) と経路の照合が同じ文字列を見るよう、ここで 1 回だけ作る。

#include <optional>
#include <string>
#include <string_view>

namespace ostiarius::server {

struct RequestTarget {
    /** 復号済みのパス (c.req.path)。 */
    std::string path;
    /** `?` より後 (復号前)。無ければ空。 */
    std::string query;
};

/** 読めなければ nullopt (400)。absolute-form (`GET http://…`) と `*` は受けない。 */
std::optional<RequestTarget> parse_request_target(std::string_view target);

/** decodeURIComponent。読めない並びはそのまま残す (Hono の tryDecodeURIComponent)。 */
std::string decode_component(std::string_view text);

/** URLSearchParams.get(key) と同じ (先勝ち、`+` は空白)。 */
std::optional<std::string> query_value(std::string_view query, std::string_view key);

} // namespace ostiarius::server
