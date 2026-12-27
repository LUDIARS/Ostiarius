// Domain: lan-http-security
#include "http_security/security_headers.hpp"

#include "lapilli/crypto.hpp"
#include "lapilli/json.hpp"
#include "contracts/contract_runtime.hpp" /* augur-inject:import:9ab3baff */
#include "../contracts/build_security_headers.hpp" /* augur-inject:contract-predicate:0dc350f2 */

namespace ostiarius::http_security {

const std::string_view kInsecureContextGuidance =
    "この画面ではパスキーとカメラを使えません。会場 kiosk での顔認証、Cocoiru、または GLAB 経由のチェックインをご利用ください。";

std::string new_script_nonce() { return lapilli::crypto::base64_encode(lapilli::crypto::random_bytes(16)); }

HeaderList build_security_headers(std::string_view nonce) { return ::augur::invoke_observed(::augur::ContractSpec{"C-20", "92a56cc5", "src/http_security/security_headers.cpp:14"}, ostiarius::contracts::build_security_headers_checks, [&]() -> HeaderList { /* augur-inject:contract-wrap:92a56cc5 */
    std::string csp = "default-src 'self'; script-src 'self' 'nonce-";
    csp.append(nonce);
    csp += "'; style-src 'self' 'unsafe-inline'; img-src 'self' data:; media-src 'self' blob: mediastream:; "
           "connect-src 'self'; object-src 'none'; base-uri 'none'; frame-ancestors 'none'; form-action 'self'";
    return {
        {"content-security-policy", std::move(csp)},
        {"x-frame-options", "DENY"},
        {"x-content-type-options", "nosniff"},
        {"referrer-policy", "no-referrer"},
    };
}, nonce); /* augur-inject:contract-end:92a56cc5 */ }

std::string secure_context_script() {
    const std::string guidance = lapilli::json::stringify(lapilli::Json(std::string(kInsecureContextGuidance)));
    return "(() => {\n"
           "  if (window.isSecureContext) return;\n"
           "  document.querySelectorAll('[data-requires-secure-context]').forEach((element) => { element.hidden = true; });\n"
           "  document.querySelectorAll('[data-insecure-context-guidance]').forEach((element) => {\n"
           "    element.hidden = false;\n"
           "    element.textContent = " + guidance + ";\n"
           "  });\n"
           "})();";
}

} // namespace ostiarius::http_security
