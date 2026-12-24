// Domain: attestation-signing
// 段1の物差し: 位置の宣言・会場登録・purpose guard・施設 ID・会場位置が Node 版と同じ答えを出すこと。
// fixture は scripts/native/make-fixtures.ts が Node 版の関数から作る。
#include <map>
#include <string>

#include "attestation/attestation.hpp"
#include "attestation/location_statement.hpp"
#include "attestation/purpose_guard.hpp"
#include "attestation/venue_registration.hpp"
#include "config/facility_id.hpp"
#include "config/facility_location.hpp"
#include "lapilli/fs.hpp"
#include "lapilli/json.hpp"
#include "lapilli/test/check.hpp"

namespace att = ostiarius::attestation;
namespace cfg = ostiarius::config;

namespace {

const lapilli::Json& fixture() {
    static const lapilli::Json value =
        lapilli::json::parse(lapilli::fs::read_file_or_throw(OSTIARIUS_NATIVE_FIXTURES "/stage1.json", 4 << 20));
    return value;
}

att::GatewayKey key() { return att::GatewayKey::from_private_pem(fixture().at("privateKeyPem").get<std::string>()); }

} // namespace

LAPILLI_TEST("sign_location_statement matches the Node token") {
    const auto k = key();
    for (const auto& c : fixture().at("locationStatements")) {
        const auto& p = c.at("payload");
        const att::LocationStatementPayload payload{p.at("lanId").get<std::string>(), p.at("facilityId").get<std::string>(),
                                                    p.at("lat").get<double>(), p.at("lon").get<double>(),
                                                    p.at("radiusM").get<std::int64_t>(), p.at("issuedAt").get<std::int64_t>()};
        LAPILLI_CHECK_EQ(att::sign_location_statement(payload, k), c.at("token").get<std::string>());
    }
}

LAPILLI_TEST("location statement issuer signs per call and is silent without a location") {
    const auto& p = fixture().at("locationStatements").at(0).at("payload");
    std::int64_t now = p.at("issuedAt").get<std::int64_t>();
    auto issue = att::create_location_statement_issuer(
        {p.at("lanId").get<std::string>(), p.at("facilityId").get<std::string>(),
         cfg::FacilityLocation{p.at("lat").get<double>(), p.at("lon").get<double>(), p.at("radiusM").get<std::int64_t>()},
         key(), [&now] { return now; }});
    const auto first = issue();
    LAPILLI_CHECK(first.has_value());
    LAPILLI_CHECK_EQ(*first, fixture().at("locationStatements").at(0).at("token").get<std::string>());
    now += 1;
    LAPILLI_CHECK(issue() != first);
    auto silent = att::create_location_statement_issuer({"lan", "fac", std::nullopt, key(), {}});
    LAPILLI_CHECK(!silent().has_value());
}

LAPILLI_TEST("sign_venue_registration_attestation matches the Node token") {
    const auto& v = fixture().at("venueRegistration");
    const auto& in = v.at("input");
    const att::VenueRegistrationAttestationInput input{in.at("placeId").get<std::string>(), in.at("lanId").get<std::string>(),
                                                       in.at("nonce").get<std::string>(), in.at("issuedAt").get<std::int64_t>()};
    LAPILLI_CHECK_EQ(att::sign_venue_registration_attestation(input, key()), v.at("token").get<std::string>());
}

LAPILLI_TEST("foreign_attestation_purpose matches foreignAttestationPurpose") {
    for (const auto& c : fixture().at("foreignPurpose")) {
        const auto actual = att::foreign_attestation_purpose(c.at("attestation").get<std::string>(),
                                                             c.at("expected").get<std::string>());
        const lapilli::Json actual_json = actual ? lapilli::Json(*actual) : lapilli::Json(nullptr);
        if (actual_json != c.at("output")) {
            std::fprintf(stderr, "  input %s / %s\n", c.at("attestation").dump().c_str(), c.at("expected").dump().c_str());
        }
        LAPILLI_CHECK_EQ(actual_json, c.at("output"));
    }
}

LAPILLI_TEST("resolve_facility_id matches resolveFacilityId") {
    for (const auto& c : fixture().at("facilityId")) {
        const auto input = c.at("input").get<std::string>();
        if (c.contains("output")) {
            LAPILLI_CHECK_EQ(cfg::resolve_facility_id(input), c.at("output").get<std::string>());
        } else {
            try {
                (void)cfg::resolve_facility_id(input);
                LAPILLI_CHECK(false);
            } catch (const cfg::FacilityIdConfigError& error) {
                LAPILLI_CHECK_EQ(std::string(error.what()), c.at("error").get<std::string>());
            }
        }
    }
}

LAPILLI_TEST("resolve_facility_location matches resolveFacilityLocation") {
    for (const auto& c : fixture().at("facilityLocation")) {
        std::map<std::string, std::string, std::less<>> values;
        for (const auto& [name, value] : c.at("env").items()) values.emplace(name, value.get<std::string>());
        const auto actual = cfg::resolve_facility_location(cfg::env_from_map(std::move(values)));
        lapilli::Json actual_json(nullptr);
        if (actual) actual_json = lapilli::Json{{"lat", actual->lat}, {"lon", actual->lon}, {"radiusM", actual->radiusM}};
        if (actual_json != c.at("output")) std::fprintf(stderr, "  env %s\n", c.at("env").dump().c_str());
        LAPILLI_CHECK_EQ(actual_json, c.at("output"));
    }
}
