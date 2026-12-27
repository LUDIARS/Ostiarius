// Domain: cernere-integration
#include "cernere/attestation_submit.hpp"

#include <algorithm>

#include "attestation/purpose_guard.hpp"
#include "server/message.hpp"
#include "contracts/contract_runtime.hpp" /* augur-inject:import:39440903 */
#include "../contracts/submit_onsite_mfa_attestation.hpp" /* augur-inject:contract-predicate:9d25ba8f */
#include "../contracts/submit_venue_registration_attestation.hpp" /* augur-inject:contract-predicate:52aefdef */

namespace ostiarius::cernere {

namespace {

using lapilli::Json;

constexpr int kTimeoutMs = 10'000;

constexpr std::string_view kLocalCodes[] = {"purpose_not_allowed", "service_token_unavailable", "cernere_unreachable", "submit_unauthorized",
                                            "submit_failed"};
constexpr std::string_view kOnsiteMfaCodes[] = {
    "invalid_format", "unknown_kiosk",    "revoked_kiosk", "invalid_signature",      "purpose_mismatch",  "nonce_unknown",
    "nonce_used",     "subject_mismatch", "stale",         "assurance_insufficient", "place_not_allowed", "mfa_revision_changed"};
constexpr std::string_view kVenueRegistrationCodes[] = {
    "invalid_format", "unknown_kiosk",    "revoked_kiosk", "invalid_signature",      "purpose_mismatch",  "nonce_unknown",
    "nonce_used",     "subject_mismatch", "stale",         "assurance_insufficient", "place_not_allowed", "organization_unknown"};

struct Endpoint {
    const char* path;
    std::string_view purpose;
    std::span<const std::string_view> error_codes;
};

SubmitError submit(const Endpoint& endpoint, const SubmitOptions& options, const std::string& attestation) {
    if (attestation::foreign_attestation_purpose(attestation, endpoint.purpose)) return "purpose_not_allowed";
    std::string token;
    try {
        token = options.service_token();
    } catch (const std::runtime_error&) {
        return "service_token_unavailable";
    }
    if (token.empty()) return "service_token_unavailable";

    portus::FetchRequest request;
    request.method = "POST";
    request.headers = {{"authorization", "Bearer " + token}, {"content-type", "application/json"}};
    request.body = lapilli::json::stringify(Json{{"attestation", attestation}});
    request.timeout_ms = kTimeoutMs;
    portus::FetchResponse response;
    try {
        response = options.fetch(options.cernere_base_url + endpoint.path, request);
    } catch (const portus::FetchError&) {
        return "cernere_unreachable";
    }
    const auto body = lapilli::json::try_parse(response.body);
    if (response.ok()) {
        const auto* accepted = server::field(body, "accepted");
        return accepted && *accepted == Json(true) ? SubmitError() : SubmitError("submit_failed");
    }
    const auto code = server::string_field(body, "error");
    if (code && has_code(endpoint.error_codes, *code)) return code;
    return response.status == 401 || response.status == 403 ? "submit_unauthorized" : "submit_failed";
}

} // namespace

std::span<const std::string_view> local_submit_error_codes() noexcept { return kLocalCodes; }
std::span<const std::string_view> onsite_mfa_error_codes() noexcept { return kOnsiteMfaCodes; }
std::span<const std::string_view> venue_registration_error_codes() noexcept { return kVenueRegistrationCodes; }

bool has_code(std::span<const std::string_view> codes, std::string_view code) noexcept {
    return std::find(codes.begin(), codes.end(), code) != codes.end();
}

SubmitError submit_onsite_mfa_attestation(const SubmitOptions& options, const std::string& attestation) { return ::augur::invoke_observed(::augur::ContractSpec{"C-13", "5ab604a0", "src/cernere/attestation_submit.cpp:73"}, ostiarius::contracts::submit_onsite_mfa_attestation_checks, [&]() -> SubmitError { /* augur-inject:contract-wrap:5ab604a0 */
    return submit({"/api/mfa/onsite/attestations", "mfa", kOnsiteMfaCodes}, options, attestation);
}, options, attestation); /* augur-inject:contract-end:5ab604a0 */ }

SubmitError submit_venue_registration_attestation(const SubmitOptions& options, const std::string& attestation) { return ::augur::invoke_observed(::augur::ContractSpec{"C-25", "14ba58c2", "src/cernere/attestation_submit.cpp:77"}, ostiarius::contracts::submit_venue_registration_attestation_checks, [&]() -> SubmitError { /* augur-inject:contract-wrap:14ba58c2 */
    return submit({"/api/auth/venue-registration/attestations", "registration", kVenueRegistrationCodes}, options, attestation);
}, options, attestation); /* augur-inject:contract-end:14ba58c2 */ }

} // namespace ostiarius::cernere
