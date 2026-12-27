// Domain: lan-http-security
#pragma once
// C-20 build_security_headers: CSP は default-src 'self' から始め、inline script は nonce だけで許し、
// framing・MIME sniffing・referrer を止める。
#include "contracts/contract_runtime.hpp"
#include "lapilli/text.hpp"

namespace ostiarius::contracts {
inline const auto build_security_headers_checks = augur::post_only([](const auto& headers, std::string_view nonce) -> augur::Verdict {
    const auto header = [&](std::string_view name) -> std::string {
        for (const auto& [key, value] : headers) {
            if (key == name) return value;
        }
        return {};
    };
    bool default_self = false;
    std::string script_src;
    for (const auto& part : lapilli::text::split(header("content-security-policy"), ';')) {
        const auto directive = lapilli::text::js_trim(part);
        if (directive == "default-src 'self'") default_self = true;
        if (script_src.empty() && lapilli::text::starts_with(directive, "script-src")) script_src = directive;
    }
    if (!default_self) return augur::fail("CSP must start from default-src 'self'");
    if (script_src.find("'unsafe-inline'") != std::string::npos) return augur::fail("inline scripts must be allowed by nonce only");
    if (script_src.find("'nonce-" + std::string(nonce) + "'") == std::string::npos) {
        return augur::fail("the script nonce must be part of script-src");
    }
    if (header("x-frame-options") != "DENY") return augur::fail("framing must be denied");
    if (header("x-content-type-options") != "nosniff") return augur::fail("MIME sniffing must be disabled");
    return header("referrer-policy") == "no-referrer" ? augur::pass() : augur::fail("referrers must not be sent");
});
}
