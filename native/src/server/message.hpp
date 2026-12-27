// Domain: native-runtime
#pragma once
// HTTP の要求と応答 (ソケットから離した形)。Portus の RequestContext / Reply との変換は portus_server.cpp だけが持つ。

#include <atomic>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "lapilli/json.hpp"
#include "portus/http_message.hpp"

namespace ostiarius::server {

using portus::HeaderList;

// Thread-safety: thread-compatible。1 つの要求は 1 つのスレッドで扱う。disconnected だけは接続の側のスレッドが立てる。
struct Request {
    std::string method;
    /** 要求行のターゲット (パス + クエリ)。受け取ったまま。 */
    std::string target;
    portus::Headers headers;
    std::string body;
    /** 接続元アドレス。取れなければ nullopt (loopback / LAN と認めない)。 */
    std::optional<std::string> remote_address;
    /** 受けた側のアドレス (Cocoiru の会場 LAN 判定だけが使う)。 */
    std::optional<std::string> local_address;
    /** TLS で受けた接続か (Host や URL の偽装を信じない)。 */
    bool tls = false;
    /** 相手が切ったら立つ。取れない所 (テスト) では nullptr。 */
    std::shared_ptr<const std::atomic<bool>> disconnected;

    bool is_disconnected() const { return disconnected && disconnected->load(); }

    /** Fetch API の Headers.get (同名は ", " でつなぐ)。 */
    std::optional<std::string> header(std::string_view lower_name) const { return headers.combined(lower_name); }
};

struct Response {
    int status = 200;
    /** 名前は小文字。 */
    HeaderList headers;
    std::string body;

    /** 同名を置き換える (Headers.set)。 */
    Response& set(std::string_view name, std::string value);
    /** 同名があれば ", " でつなぐ (Headers.append)。set-cookie だけは行を分ける。 */
    Response& append(std::string_view name, std::string value);
    bool has(std::string_view name) const;
    std::optional<std::string> header(std::string_view name) const;
};

/** Hono の c.json と同じ形 (`content-type: application/json`、JSON.stringify の書式)。 */
Response json_response(const lapilli::Json& body, int status = 200);
/** `{"error": code}` */
Response error_response(std::string_view code, int status);
/** c.text: `text/plain; charset=UTF-8` */
Response text_response(std::string body, int status = 200);
/** c.html: `text/html; charset=UTF-8` */
Response html_response(std::string body, int status = 200);

/** `await c.req.json().catch(() => null)`: 本文を JSON として読む。読めなければ nullopt (JSON の null も値として返る)。 */
std::optional<lapilli::Json> json_body(const Request& request);

/** object[key] が文字列ならその値。object でない・無い・文字列でないなら nullopt。 */
std::optional<std::string> string_field(const std::optional<lapilli::Json>& object, std::string_view key);
/** object[key] !== undefined ならその値への参照 (null ポインタなら無い)。 */
const lapilli::Json* field(const lapilli::Json& object, std::string_view key);
const lapilli::Json* field(const std::optional<lapilli::Json>& object, std::string_view key);
/** 一時値の中を指すポインタを返さない。 */
const lapilli::Json* field(lapilli::Json&& object, std::string_view key) = delete;
const lapilli::Json* field(std::optional<lapilli::Json>&& object, std::string_view key) = delete;

} // namespace ostiarius::server
