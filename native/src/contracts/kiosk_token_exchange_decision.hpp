// Domain: checkin-verification
#pragma once
// C-21 kiosk_token_exchange_decision: 共有 token を cookie へ交換してよいのは loopback か TLS のときだけ。
#include "contracts/contract_runtime.hpp"
#include "http_security/transport.hpp"
#include "kiosk/authorization.hpp"

namespace ostiarius::contracts {
inline const auto kiosk_token_exchange_decision_checks = augur::post_only([](const auto& result, const auto& transport) -> augur::Verdict {
    using kiosk::TokenExchangeDecision;
    if (transport == http_security::TransportClass::insecure) {
        return result == TokenExchangeDecision::secure_transport_required ? augur::pass()
                                                                          : augur::fail("a plain LAN connection must not exchange the kiosk token");
    }
    return result == TokenExchangeDecision::allowed ? augur::pass() : augur::fail("loopback and TLS connections may exchange the kiosk token");
});
}
