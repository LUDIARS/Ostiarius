// Domain: lan-http-security
#pragma once
// server/http-security/transport.ts と forwarded-headers.ts の純関数部分の移植
// (spec/feature/lan-https-and-lan-url.md §8)。接続情報の取り出し (TLS か・接続元アドレス) は
// HTTP サーバ側 (段4、Portus) が担い、ここは判定だけを持つ。

#include <array>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace ostiarius::http_security {

/** 逆プロキシ・トンネルを経由したことを示すヘッダ。付いていれば loopback / LAN の特権を外す (fail-closed)。 */
inline constexpr std::array<std::string_view, 7> kForwardedHeaders = {
    "x-forwarded-for", "x-forwarded-host", "x-forwarded-proto", "forwarded", "cf-connecting-ip", "cf-ray", "x-real-ip",
};

/** 中継を示すヘッダが 1 つでも付いていれば true。`has` はヘッダ名 (小文字) の有無を答える。 */
bool has_forwarded_headers(const std::function<bool(std::string_view name)>& has);

enum class TransportClass { tls, loopback, insecure };

struct TransportFacts {
    bool tls = false;
    bool forwarded = false;
    /** 接続元アドレス。取れなければ nullopt (loopback と認めない)。 */
    std::optional<std::string> remote_address;
};

/** 転送路を 3 つに分類する (C-15)。秘密と顔データを流してよいのは tls と loopback だけ。 */
TransportClass classify_transport(const TransportFacts& facts);

/** "tls" / "loopback" / "insecure" */
std::string_view to_string(TransportClass value) noexcept;

} // namespace ostiarius::http_security
