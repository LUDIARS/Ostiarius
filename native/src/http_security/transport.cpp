// Domain: lan-http-security
#include "http_security/transport.hpp"

#include "http_security/loopback.hpp"
#include "contracts/contract_runtime.hpp" /* augur-inject:import:7c03e153 */
#include "../contracts/classify_transport.hpp" /* augur-inject:contract-predicate:a6edcf3b */

namespace ostiarius::http_security {

bool has_forwarded_headers(const std::function<bool(std::string_view name)>& has) {
    for (const auto name : kForwardedHeaders) {
        if (has(name)) return true;
    }
    return false;
}

TransportClass classify_transport(const TransportFacts& facts) { return ::augur::invoke_observed(::augur::ContractSpec{"C-15", "b0e2a60f", "src/http_security/transport.cpp:15"}, ostiarius::contracts::classify_transport_checks, [&]() -> TransportClass { /* augur-inject:contract-wrap:b0e2a60f */
    if (facts.tls) return TransportClass::tls;
    if (facts.forwarded) return TransportClass::insecure;
    const auto address = facts.remote_address ? std::optional<std::string_view>(*facts.remote_address) : std::nullopt;
    return is_loopback_address(address) ? TransportClass::loopback : TransportClass::insecure;
}, facts); /* augur-inject:contract-end:b0e2a60f */ }

std::string_view to_string(TransportClass value) noexcept {
    switch (value) {
    case TransportClass::tls: return "tls";
    case TransportClass::loopback: return "loopback";
    case TransportClass::insecure: return "insecure";
    }
    return "insecure";
}

} // namespace ostiarius::http_security
