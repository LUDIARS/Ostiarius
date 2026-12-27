// Domain: checkin-verification
#pragma once
// Node 版の経路が使う 2 つの寛容な base64 デコーダの再現。
//
// assertion の clientDataJSON は 2 か所で読まれる。challenge を取り出す側 (passkey-checkin.ts) は Node の
// Buffer.from(text, 'base64url')、検証する側 (@simplewebauthn/server) は @hexagon/base64。正しい base64url では同じ
// 結果になるが、余分な文字や詰め物があるときの読み方が違うので、判定を揃えるために両方を置く。
// 正しい符号だけを受けてよい所では lapilli::crypto の厳密なデコーダを使う。

#include <optional>
#include <string>
#include <string_view>

#include "lapilli/json.hpp"

namespace ostiarius::webauthn {

/** Buffer.from(text, 'base64' / 'base64url'): 両方の字母を受け、字母でない文字は飛ばし、`=` で終わる。 */
std::string node_base64_decode(std::string_view text);

/** @hexagon/base64 toArrayBuffer(text, true): 字母でない文字を 0 として読む。長さは floor(len * 0.75)。 */
std::string hexagon_base64url_decode(std::string_view utf8);

/** isoBase64URL.isBase64URL: `=` を除いた残りが base64url の字母だけ (空は真)。 */
bool is_base64url(std::string_view text) noexcept;

/** isoBase64URL.trimPadding: `=` をすべて除く。 */
std::string trim_padding(std::string_view text);

/** passkey-checkin.ts の isCanonicalBase64Url: 空でなく、詰め物が無く、余りのビットが 0。 */
bool is_canonical_base64url(std::string_view text);

/** JSON.parse。lapilli::json (nlohmann) は先頭の BOM を黙って飛ばすが、JSON.parse は構文エラーにする。 */
std::optional<lapilli::Json> parse_client_data(std::string_view text);

} // namespace ostiarius::webauthn
