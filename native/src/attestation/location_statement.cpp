// Domain: facility-location
#include "attestation/location_statement.hpp"

#include <chrono>
#include "contracts/contract_runtime.hpp" /* augur-inject:import:e5591f9d */
#include "../contracts/sign_location_statement.hpp" /* augur-inject:contract-predicate:b30421c4 */

namespace ostiarius::attestation {

lapilli::Json canonical_location_payload(const LocationStatementPayload& p) {
    lapilli::Json out = lapilli::Json::object();
    out["lanId"] = p.lanId;
    out["facilityId"] = p.facilityId;
    out["lat"] = p.lat;
    out["lon"] = p.lon;
    out["radiusM"] = p.radiusM;
    out["issuedAt"] = p.issuedAt;
    out["purpose"] = "location";
    return out;
}

std::string sign_location_statement(const LocationStatementPayload& payload, const GatewayKey& key) { return ::augur::invoke_observed(::augur::ContractSpec{"C-22", "696ed9dd", "src/attestation/location_statement.cpp:20"}, ostiarius::contracts::sign_location_statement_checks, [&]() -> std::string { /* augur-inject:contract-wrap:696ed9dd */
    return sign_compact_payload(canonical_location_payload(payload), key);
}, payload, key); /* augur-inject:contract-end:696ed9dd */ }

std::function<std::optional<std::string>()> create_location_statement_issuer(LocationStatementIssuerDeps deps) {
    if (!deps.location) return [] { return std::optional<std::string>{}; };
    if (!deps.now) {
        deps.now = [] {
            return std::chrono::duration_cast<std::chrono::milliseconds>(
                       std::chrono::system_clock::now().time_since_epoch())
                .count();
        };
    }
    return [deps = std::move(deps)]() -> std::optional<std::string> {
        return sign_location_statement({deps.lanId, deps.facilityId, deps.location->lat, deps.location->lon,
                                        deps.location->radiusM, deps.now()},
                                       deps.key);
    };
}

} // namespace ostiarius::attestation
