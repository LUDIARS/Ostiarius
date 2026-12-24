// Domain: native-runtime
#pragma once
// App を Portus の HttpServer へつなぐ。全メソッド・全パスを App へ渡し、知らないパスにも守りと防御ヘッダを効かせる。

#include <cstddef>
#include <memory>

#include "portus/event_loop.hpp"
#include "portus/http.hpp"
#include "server/app.hpp"

namespace ostiarius::server {

/** JSON だけの経路の本文上限。Node 版は上限を持たない (メモリを使い切られない上限をここで置く)。 */
inline constexpr std::size_t kDefaultBodyBytes = std::size_t{1} << 20;
/** 顔のフレーム (640x480 の JPEG) を受ける経路の上限。 */
inline constexpr std::size_t kFrameBodyBytes = std::size_t{8} << 20;
/** 職員が選んだ写真ファイルを受ける経路の上限。 */
inline constexpr std::size_t kPhotoBodyBytes = std::size_t{32} << 20;

/** tls があれば HTTPS で待ち受ける。App は server より長く生きること。 */
std::unique_ptr<portus::HttpServer> make_portus_server(portus::EventLoop& loop, App& app,
                                                       std::shared_ptr<const portus::TlsServerContext> tls);

} // namespace ostiarius::server
