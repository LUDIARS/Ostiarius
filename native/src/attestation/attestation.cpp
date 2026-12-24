// Domain: attestation-signing
#include "attestation/attestation.hpp"

#include <openssl/bio.h>
#include <openssl/evp.h>
#include <openssl/pem.h>

#include "lapilli/crypto.hpp"
#include "contracts/contract_runtime.hpp" /* augur-inject:import:47f9326a */
#include "../contracts/sign_attestation.hpp" /* augur-inject:contract-predicate:e1e23452 */

namespace ostiarius::attestation {

struct GatewayKey::Impl {
    EVP_PKEY* pkey = nullptr;
    ~Impl() { EVP_PKEY_free(pkey); }
};

namespace {

constexpr std::size_t kMaxPemBytes = 16 * 1024;
constexpr std::size_t kMaxTokenBytes = 64 * 1024;

std::shared_ptr<GatewayKey::Impl> read_pem(std::string_view pem, bool is_private) {
    if (pem.size() > kMaxPemBytes) throw KeyError("PEM が大きすぎる");
    BIO* bio = BIO_new_mem_buf(pem.data(), static_cast<int>(pem.size()));
    if (!bio) throw KeyError("BIO_new_mem_buf に失敗");
    EVP_PKEY* pkey = is_private ? PEM_read_bio_PrivateKey(bio, nullptr, nullptr, nullptr)
                                : PEM_read_bio_PUBKEY(bio, nullptr, nullptr, nullptr);
    BIO_free(bio);
    if (!pkey) throw KeyError(is_private ? "秘密鍵 PEM を読めない" : "公開鍵 PEM を読めない");
    auto impl = std::make_shared<GatewayKey::Impl>();
    impl->pkey = pkey;
    if (EVP_PKEY_get_id(pkey) != EVP_PKEY_ED25519) throw KeyError("ed25519 鍵ではありません");
    return impl;
}

template <class Write>
std::string write_pem(Write write) {
    BIO* bio = BIO_new(BIO_s_mem());
    if (!bio) throw KeyError("BIO_new に失敗");
    std::string out;
    if (write(bio) == 1) {
        char* data = nullptr;
        const long size = BIO_get_mem_data(bio, &data);
        if (size > 0) out.assign(data, static_cast<std::size_t>(size));
    }
    BIO_free(bio);
    if (out.empty()) throw KeyError("鍵の PEM を書けない");
    return out;
}

} // namespace

GatewayKey GatewayKey::from_private_pem(std::string_view pem) { return GatewayKey(read_pem(pem, true), true); }

GatewayKey GatewayKey::from_public_pem(std::string_view pem) { return GatewayKey(read_pem(pem, false), false); }

GatewayKey GatewayKey::generate() {
    auto impl = std::make_shared<Impl>();
    impl->pkey = EVP_PKEY_Q_keygen(nullptr, nullptr, "ED25519");
    if (!impl->pkey) throw KeyError("Ed25519 鍵を作れない");
    return GatewayKey(std::move(impl), true);
}

std::string GatewayKey::public_key_pem() const {
    return write_pem([&](BIO* bio) { return PEM_write_bio_PUBKEY(bio, impl_->pkey); });
}

std::string GatewayKey::private_key_pem() const {
    if (!has_private_) throw KeyError("秘密鍵が無い");
    return write_pem([&](BIO* bio) { return PEM_write_bio_PKCS8PrivateKey(bio, impl_->pkey, nullptr, nullptr, 0, nullptr, nullptr); });
}

std::string GatewayKey::sign(std::string_view data) const {
    if (!has_private_) throw KeyError("秘密鍵が無いので署名できない");
    EVP_MD_CTX* ctx = EVP_MD_CTX_new();
    if (!ctx) throw KeyError("EVP_MD_CTX_new に失敗");
    std::string sig(64, '\0');
    std::size_t sig_len = sig.size();
    const bool ok = EVP_DigestSignInit(ctx, nullptr, nullptr, nullptr, impl_->pkey) == 1 &&
                    EVP_DigestSign(ctx, reinterpret_cast<unsigned char*>(sig.data()), &sig_len,
                                   reinterpret_cast<const unsigned char*>(data.data()), data.size()) == 1;
    EVP_MD_CTX_free(ctx);
    if (!ok) throw KeyError("Ed25519 署名に失敗");
    sig.resize(sig_len);
    return sig;
}

bool GatewayKey::verify(std::string_view data, std::string_view signature) const {
    EVP_MD_CTX* ctx = EVP_MD_CTX_new();
    if (!ctx) return false;
    const bool ok = EVP_DigestVerifyInit(ctx, nullptr, nullptr, nullptr, impl_->pkey) == 1 &&
                    EVP_DigestVerify(ctx, reinterpret_cast<const unsigned char*>(signature.data()), signature.size(),
                                     reinterpret_cast<const unsigned char*>(data.data()), data.size()) == 1;
    EVP_MD_CTX_free(ctx);
    return ok;
}

lapilli::Json canonical_payload(const SignableAttestation& p) {
    lapilli::Json out = lapilli::Json::object();
    out["sub"] = p.sub ? lapilli::Json(*p.sub) : lapilli::Json(nullptr);
    out["placeId"] = p.placeId;
    out["lanId"] = p.lanId;
    out["nonce"] = p.nonce;
    out["issuedAt"] = p.issuedAt;
    out["method"] = p.method;
    out["assurance"] = p.assurance;
    out["purpose"] = p.purpose;
    return out;
}

std::string sign_compact_payload(const lapilli::Json& payload, const GatewayKey& key) {
    const std::string body = lapilli::crypto::base64url_encode(lapilli::json::stringify(payload));
    return body + "." + lapilli::crypto::base64url_encode(key.sign(body));
}

std::string sign_attestation(const SignableAttestation& payload, const GatewayKey& key) { return ::augur::invoke_observed(::augur::ContractSpec{"C-10", "281f53f4", "src/attestation/attestation.cpp:116"}, ostiarius::contracts::sign_attestation_checks, [&]() -> std::string { /* augur-inject:contract-wrap:281f53f4 */
    return sign_compact_payload(canonical_payload(payload), key);
}, payload, key); /* augur-inject:contract-end:281f53f4 */ }

VerifyResult verify_attestation(std::string_view token, const GatewayKey& key) {
    if (token.size() > kMaxTokenBytes) return {};
    const auto dot = token.find('.');
    if (dot == std::string_view::npos || dot == 0 || dot + 1 >= token.size()) return {};
    const std::string_view body = token.substr(0, dot);
    std::string_view sig_text = token.substr(dot + 1);
    // Node 版は split('.') の 2 要素目だけを見る。3 つ目以降は無視される。
    if (const auto extra = sig_text.find('.'); extra != std::string_view::npos) sig_text = sig_text.substr(0, extra);
    const auto sig = lapilli::crypto::base64url_decode(sig_text);
    if (!sig || !key.verify(body, *sig)) return {};
    const auto json_text = lapilli::crypto::base64url_decode(body);
    if (!json_text) return {};
    auto parsed = lapilli::json::try_parse(*json_text);
    if (!parsed) return {};
    return {true, std::move(*parsed)};
}

} // namespace ostiarius::attestation
