// Domain: facility-location
#pragma once
// server/location-statement.ts の移植。位置の宣言 (spec/feature/gps-location-statement.md §3)。
// 形式は attestation と同じ compact 署名で、キー順は固定:
//   { lanId, facilityId, lat, lon, radiusM, issuedAt, purpose: "location" }

#include <cstdint>
#include <functional>
#include <optional>
#include <string>

#include "attestation/attestation.hpp"
#include "config/facility_location.hpp"

namespace ostiarius::attestation {

struct LocationStatementPayload {
    std::string lanId;
    std::string facilityId;
    double lat = 0;
    double lon = 0;
    std::int64_t radiusM = 0;
    std::int64_t issuedAt = 0;
};

lapilli::Json canonical_location_payload(const LocationStatementPayload& payload);

std::string sign_location_statement(const LocationStatementPayload& payload, const GatewayKey& key);

struct LocationStatementIssuerDeps {
    std::string lanId;
    std::string facilityId;
    std::optional<config::FacilityLocation> location;
    GatewayKey key;
    std::function<std::int64_t()> now; // 空なら現在時刻 (epoch ms)
};

/** 要求ごとに新しく署名する発行関数。位置が未設定なら常に nullopt (宣言を出さない)。 */
std::function<std::optional<std::string>()> create_location_statement_issuer(LocationStatementIssuerDeps deps);

} // namespace ostiarius::attestation
