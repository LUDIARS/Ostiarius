// Domain: attestation-signing
// 段0の物差し: Node 版 signAttestation が出した token と同じ token を C++ が出すこと。
// fixture は scripts/native/make-fixtures.ts が作る (使い捨てのテスト鍵)。
#include <string>

#include "attestation/attestation.hpp"
#include "lapilli/crypto.hpp"
#include "lapilli/fs.hpp"
#include "lapilli/json.hpp"
#include "lapilli/test/check.hpp"

namespace att = ostiarius::attestation;

namespace {

lapilli::Json load_fixture() {
    return lapilli::json::parse(lapilli::fs::read_file_or_throw(OSTIARIUS_NATIVE_FIXTURES "/attestation.json", 1 << 20));
}

att::SignableAttestation from_json(const lapilli::Json& j) {
    att::SignableAttestation p;
    if (!j.at("sub").is_null()) p.sub = j.at("sub").get<std::string>();
    p.placeId = j.at("placeId").get<std::string>();
    p.lanId = j.at("lanId").get<std::string>();
    p.nonce = j.at("nonce").get<std::string>();
    p.issuedAt = j.at("issuedAt").get<std::int64_t>();
    p.method = j.at("method").get<std::string>();
    p.assurance = j.at("assurance").get<std::string>();
    p.purpose = j.at("purpose").get<std::string>();
    return p;
}

} // namespace

LAPILLI_TEST("sign_attestation matches the Node token byte for byte") {
    const auto fixture = load_fixture();
    const auto key = att::GatewayKey::from_private_pem(fixture.at("privateKeyPem").get<std::string>());
    for (const auto& c : fixture.at("cases")) {
        LAPILLI_CHECK_EQ(att::sign_attestation(from_json(c.at("payload")), key), c.at("token").get<std::string>());
    }
}

LAPILLI_TEST("public key PEM matches the Node SPKI export") {
    const auto fixture = load_fixture();
    const auto key = att::GatewayKey::from_private_pem(fixture.at("privateKeyPem").get<std::string>());
    LAPILLI_CHECK_EQ(key.public_key_pem(), fixture.at("publicKeyPem").get<std::string>());
}

LAPILLI_TEST("verify_attestation accepts Node tokens and rejects tampering") {
    const auto fixture = load_fixture();
    const auto pub = att::GatewayKey::from_public_pem(fixture.at("publicKeyPem").get<std::string>());
    for (const auto& c : fixture.at("cases")) {
        const auto token = c.at("token").get<std::string>();
        const auto result = att::verify_attestation(token, pub);
        LAPILLI_CHECK(result.ok);
        LAPILLI_CHECK(result.payload.has_value() && *result.payload == c.at("payload"));
        std::string tampered = token;
        tampered[0] = tampered[0] == 'e' ? 'f' : 'e';
        LAPILLI_CHECK(!att::verify_attestation(tampered, pub).ok);
    }
    LAPILLI_CHECK(!att::verify_attestation("", pub).ok);
    LAPILLI_CHECK(!att::verify_attestation("only-body", pub).ok);
    LAPILLI_CHECK(!att::verify_attestation(".sig", pub).ok);
}

LAPILLI_TEST("non-Ed25519 keys are refused like assertEd25519") {
    // P-256 の使い捨て鍵 (テスト専用)。
    const std::string ec_pem =
        "-----BEGIN PRIVATE KEY-----\n"
        "MIGHAgEAMBMGByqGSM49AgEGCCqGSM49AwEHBG0wawIBAQQgevZzL1gdAFr88hb2\n"
        "OF/2NxApJCzGCEDdfSp6VQO30hyhRANCAAQRWz+jn65BtOMvdyHKcvjBeBSDZH2r\n"
        "1RTwjmYSi9R/zpBnuQ4EiMnCqfMPWiZqB4QdbAd0E7oQAAHBrIXbJLEC\n"
        "-----END PRIVATE KEY-----\n";
    LAPILLI_CHECK_THROWS_AS(att::GatewayKey::from_private_pem(ec_pem), att::KeyError);
    LAPILLI_CHECK_THROWS_AS(att::GatewayKey::from_private_pem("not a pem"), att::KeyError);
}
