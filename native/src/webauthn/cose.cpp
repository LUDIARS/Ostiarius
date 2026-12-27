// Domain: checkin-verification
#include "webauthn/cose.hpp"

#include <openssl/bn.h>
#include <openssl/core_names.h>
#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/param_build.h>

#include <memory>

#include "crypto/openssl_bytes.hpp"
#include "webauthn/cbor.hpp"

namespace ostiarius::webauthn {
namespace {

// COSE_Key のラベル。-1〜-3 の意味は鍵の種類で変わる。
constexpr double kKty = 1;
constexpr double kAlg = 3;
constexpr double kCrvOrN = -1;
constexpr double kXOrE = -2;
constexpr double kY = -3;

template <auto Free>
struct Deleter {
    template <class T>
    void operator()(T* value) const noexcept {
        Free(value);
    }
};
using KeyPtr = std::unique_ptr<EVP_PKEY, Deleter<EVP_PKEY_free>>;
using KeyCtxPtr = std::unique_ptr<EVP_PKEY_CTX, Deleter<EVP_PKEY_CTX_free>>;
using MdCtxPtr = std::unique_ptr<EVP_MD_CTX, Deleter<EVP_MD_CTX_free>>;
using ParamBuilderPtr = std::unique_ptr<OSSL_PARAM_BLD, Deleter<OSSL_PARAM_BLD_free>>;
using ParamsPtr = std::unique_ptr<OSSL_PARAM, Deleter<OSSL_PARAM_free>>;
using NumberPtr = std::unique_ptr<BIGNUM, Deleter<BN_free>>;

const std::string& required_bytes(const cbor::Value& key, double label, const char* name) {
    const cbor::Value* value = key.get(label);
    if (!value || value->kind != cbor::Value::Kind::bytes || value->data.empty()) {
        throw CoseError(std::string("Public key was missing ") + name);
    }
    return value->data;
}

void require_number(const cbor::Value& key, double label, double expected, const char* name) {
    const cbor::Value* value = key.get(label);
    if (!value || !value->is_number(expected)) throw CoseError(std::string("Unsupported COSE ") + name);
}

KeyPtr key_from_params(const char* type, OSSL_PARAM* params) {
    const KeyCtxPtr ctx(EVP_PKEY_CTX_new_from_name(nullptr, type, nullptr));
    EVP_PKEY* raw = nullptr;
    if (!ctx || EVP_PKEY_fromdata_init(ctx.get()) != 1 ||
        EVP_PKEY_fromdata(ctx.get(), &raw, EVP_PKEY_PUBLIC_KEY, params) != 1) {
        ERR_clear_error();
        throw CoseError("Public key could not be imported");
    }
    return KeyPtr(raw);
}

KeyPtr ec_key(const cbor::Value& key) {
    constexpr std::size_t kCoordinate = 32;
    require_number(key, kAlg, -7, "alg (EC2)");
    require_number(key, kCrvOrN, 1, "crv (EC2)");
    const std::string& x = required_bytes(key, kXOrE, "x (EC2)");
    const std::string& y = required_bytes(key, kY, "y (EC2)");
    if (x.size() != kCoordinate || y.size() != kCoordinate) throw CoseError("Unexpected EC2 coordinate length");
    std::string point = "\x04" + x + y;
    std::string group = "prime256v1";
    OSSL_PARAM params[] = {
        OSSL_PARAM_construct_utf8_string(OSSL_PKEY_PARAM_GROUP_NAME, group.data(), 0),
        OSSL_PARAM_construct_octet_string(OSSL_PKEY_PARAM_PUB_KEY, point.data(), point.size()),
        OSSL_PARAM_construct_end(),
    };
    return key_from_params("EC", params);
}

KeyPtr rsa_key(const cbor::Value& key) {
    require_number(key, kAlg, -257, "alg (RSA)");
    const std::string& n = required_bytes(key, kCrvOrN, "n (RSA)");
    const std::string& e = required_bytes(key, kXOrE, "e (RSA)");
    if (n.size() > 2048 || e.size() > 8) throw CoseError("RSA key is too large");
    const NumberPtr n_value(BN_bin2bn(crypto::openssl_bytes(n), crypto::openssl_length(n.size()), nullptr));
    const NumberPtr e_value(BN_bin2bn(crypto::openssl_bytes(e), crypto::openssl_length(e.size()), nullptr));
    const ParamBuilderPtr builder(OSSL_PARAM_BLD_new());
    if (!n_value || !e_value || !builder || OSSL_PARAM_BLD_push_BN(builder.get(), OSSL_PKEY_PARAM_RSA_N, n_value.get()) != 1 ||
        OSSL_PARAM_BLD_push_BN(builder.get(), OSSL_PKEY_PARAM_RSA_E, e_value.get()) != 1) {
        throw CoseError("Public key could not be imported");
    }
    const ParamsPtr params(OSSL_PARAM_BLD_to_param(builder.get()));
    if (!params) throw CoseError("Public key could not be imported");
    return key_from_params("RSA", params.get());
}

KeyPtr ed25519_key(const cbor::Value& key) {
    require_number(key, kAlg, -8, "alg (OKP)");
    require_number(key, kCrvOrN, 6, "crv (OKP)");
    const std::string& x = required_bytes(key, kXOrE, "x (OKP)");
    KeyPtr out(EVP_PKEY_new_raw_public_key(EVP_PKEY_ED25519, nullptr, crypto::openssl_bytes(x), x.size()));
    if (!out) {
        ERR_clear_error();
        throw CoseError("Public key could not be imported");
    }
    return out;
}

bool verify(EVP_PKEY* key, const EVP_MD* digest, std::string_view data, std::string_view signature) {
    const MdCtxPtr ctx(EVP_MD_CTX_new());
    if (!ctx) throw CoseError("EVP_MD_CTX_new failed");
    const bool ok = EVP_DigestVerifyInit(ctx.get(), nullptr, digest, nullptr, key) == 1 &&
                    EVP_DigestVerify(ctx.get(), crypto::openssl_bytes(signature), signature.size(), crypto::openssl_bytes(data), data.size()) == 1;
    if (!ok) ERR_clear_error();
    return ok;
}

} // namespace

bool verify_cose_signature(std::string_view cose_key, std::string_view data, std::string_view signature) {
    cbor::Value key;
    try {
        key = cbor::decode_first(cose_key);
    } catch (const cbor::CborError& error) {
        throw CoseError(error.what());
    }
    const cbor::Value* kty = key.get(kKty);
    if (!kty) throw CoseError("Public key was missing kty");
    if (kty->is_number(2)) return verify(ec_key(key).get(), EVP_sha256(), data, signature);
    if (kty->is_number(3)) return verify(rsa_key(key).get(), EVP_sha256(), data, signature);
    if (kty->is_number(1)) return verify(ed25519_key(key).get(), nullptr, data, signature);
    throw CoseError("Unsupported COSE kty");
}

} // namespace ostiarius::webauthn
