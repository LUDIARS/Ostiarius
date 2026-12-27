// Domain: tls-acme-dns01
#pragma once
// ACME の CLI が外の世界に触る口。テストでは偽物を渡す。

#include <cstdint>
#include <functional>
#include <string>

#include "http_security/nonce.hpp"
#include "net/dns_client.hpp"
#include "server/fetch.hpp"

namespace ostiarius::acme {

struct Io {
    server::Fetch fetch;
    net::DnsQuery dns;
    std::function<void(std::int64_t milliseconds)> sleep;
    http_security::Clock now = http_security::system_now_ms;
    /** 続けるが運用者に知らせること (標準エラーへ 1 行)。 */
    std::function<void(const std::string& line)> warn;
};

} // namespace ostiarius::acme
