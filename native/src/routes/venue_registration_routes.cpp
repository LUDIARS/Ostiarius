// Domain: venue-registration
#include "routes/venue_registration_routes.hpp"

#include <algorithm>

#include "http_security/lan_guard.hpp"
#include "routes/cernere_nonce.hpp"
#include "server/app.hpp"

namespace ostiarius::routes {

using server::Context;
using server::error_response;
using server::Response;

namespace {

constexpr std::size_t kNonceLength = 43;

Response issue(const venue_registration::IssueDeps& deps, const server::Request& request) {
    if (!http_security::is_lan(server::transport_facts(request))) return error_response("lan_required", 403);
    const auto nonce = cernere_nonce(request);
    if (!nonce) return error_response("bad_request", 400);
    const auto error = venue_registration::issue_venue_registration(deps, *nonce);
    if (!error) return server::json_response(lapilli::Json{{"state", "submitted"}}, 202);
    if (*error == venue_registration::kNonceReused) return error_response(*error, 409);
    return error_response(*error, cernere::has_code(cernere::venue_registration_error_codes(), *error) ? 422 : 502);
}

} // namespace

std::optional<std::string> cernere_nonce(const server::Request& request) {
    auto nonce = server::string_field(server::json_body(request), "nonce");
    if (!nonce || nonce->size() != kNonceLength) return std::nullopt;
    const bool is_base64url = std::all_of(nonce->begin(), nonce->end(), [](char c) {
        return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
    });
    return is_base64url ? nonce : std::nullopt;
}

void add_venue_registration_routes(server::Router& router, const venue_registration::IssueDeps& deps) {
    router.post("/api/venue-registration/sessions",
                [deps](Context& context) { return issue(deps, context.request).set("cache-control", "no-store"); });
}

} // namespace ostiarius::routes
