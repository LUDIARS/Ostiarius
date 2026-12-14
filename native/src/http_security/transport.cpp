#include "http_security/transport.hpp"

#include "http_security/loopback.hpp"

namespace ostiarius::http_security {

bool has_forwarded_headers(const std::function<bool(std::string_view name)>& has) {
    for (const auto name : kForwardedHeaders) {
        if (has(name)) return true;
    }
    return false;
}

TransportClass classify_transport(const TransportFacts& facts) {
    if (facts.tls) return TransportClass::tls;
    if (facts.forwarded) return TransportClass::insecure;
    const auto address = facts.remote_address ? std::optional<std::string_view>(*facts.remote_address) : std::nullopt;
    return is_loopback_address(address) ? TransportClass::loopback : TransportClass::insecure;
}

std::string_view to_string(TransportClass value) noexcept {
    switch (value) {
    case TransportClass::tls: return "tls";
    case TransportClass::loopback: return "loopback";
    case TransportClass::insecure: return "insecure";
    }
    return "insecure";
}

} // namespace ostiarius::http_security
