// Domain: attestation-signing
#pragma once
// server/attestation.ts と server/attestation-key.ts の C++ 移植 (段0: 署名と検証だけ)。
//
// 形式は CONTRACTS §1 と同じ: base64url(JSON payload) + "." + base64url(Ed25519 署名)。
// Aedilis / Cernere がゲートウェイ公開鍵 (SPKI PEM) で検証するので、payload のキー順・
// JSON の書式 (JSON.stringify と同じ) を変えてはいけない。

#include <cstdint>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>

#include "lapilli/json.hpp"

namespace ostiarius::attestation {

class KeyError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

/** Ed25519 の鍵 (秘密鍵があれば署名もできる)。OpenSSL の EVP_PKEY を持つ。 */
class GatewayKey {
public:
    /** PKCS#8 PEM の Ed25519 秘密鍵。Ed25519 でなければ KeyError (Node 版の assertEd25519)。 */
    static GatewayKey from_private_pem(std::string_view pem);
    /** 新しい鍵を作る。 */
    static GatewayKey generate();
    /** SPKI PEM の Ed25519 公開鍵 (検証だけ)。 */
    static GatewayKey from_public_pem(std::string_view pem);

    /** SPKI PEM。Aedilis の gateway_registry に登録する値。 */
    std::string public_key_pem() const;
    /** PKCS#8 PEM (暗号化なし)。鍵ファイルへ書くためだけに使う。 */
    std::string private_key_pem() const;
    bool has_private() const noexcept { return has_private_; }

    std::string sign(std::string_view data) const;
    bool verify(std::string_view data, std::string_view signature) const;

    struct Impl;
    GatewayKey(std::shared_ptr<Impl> impl, bool has_private) : impl_(std::move(impl)), has_private_(has_private) {}

private:
    std::shared_ptr<Impl> impl_;
    bool has_private_ = false;
};

/** 新しく署名する payload。sub は会場登録 (purpose=registration) だけ null。 */
struct SignableAttestation {
    std::optional<std::string> sub;
    std::string placeId;
    std::string lanId;
    std::string nonce;
    std::int64_t issuedAt = 0;
    std::string method;
    std::string assurance;
    std::string purpose;
};

/** ATTESTATION_FIELD_ORDER の順に組んだ JSON。 */
lapilli::Json canonical_payload(const SignableAttestation& payload);

/** 組み直し済みの payload を compact 形式にする (signCompactPayload)。 */
std::string sign_compact_payload(const lapilli::Json& payload, const GatewayKey& key);

std::string sign_attestation(const SignableAttestation& payload, const GatewayKey& key);

struct VerifyResult {
    bool ok = false;
    std::optional<lapilli::Json> payload;
};

VerifyResult verify_attestation(std::string_view token, const GatewayKey& key);

} // namespace ostiarius::attestation
