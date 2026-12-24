// Domain: lan-http-security
#pragma once
// C-15 classify_transport: TLS は tls、中継ヘッダ付きの平文は insecure、残りは loopback 判定どおり。
#include "contracts/contract_runtime.hpp"
#include "http_security/loopback.hpp"

namespace ostiarius::contracts {
inline const auto classify_transport_checks = augur::post_only([](const auto& result, const auto& facts) -> augur::Verdict {
    using http_security::TransportClass;
    if (facts.tls) return result == TransportClass::tls ? augur::pass() : augur::fail("a TLS connection must be classified as tls");
    if (facts.forwarded) {
        return result == TransportClass::insecure ? augur::pass() : augur::fail("a relayed plain connection must never count as loopback");
    }
    const bool loopback = facts.remote_address && http_security::is_loopback_address(std::string_view(*facts.remote_address));
    const auto expected = loopback ? TransportClass::loopback : TransportClass::insecure;
    return result == expected ? augur::pass()
                              : augur::fail(loopback ? "a plain connection must be classified as loopback"
                                                     : "a plain connection must be classified as insecure");
});
}
