// Domain: lan-dns-publication
#pragma once
// dns_client のうち、OS ごとに違う所。実装は dns_client_win.cpp と dns_client_posix.cpp で、CMake がどちらか 1 つを選ぶ。
// system_dns_servers() (dns_client.hpp) の実装も同じ 2 つに置く。

#include "portus/socket.hpp"

namespace ostiarius::net::detail {

/** fd が events (POLLIN など) になるのを待つ。なれば正、時間切れは 0、失敗は負。 */
int poll_one(portus::socket_t fd, short events, int timeout_ms);

} // namespace ostiarius::net::detail
