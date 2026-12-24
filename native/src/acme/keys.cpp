// Domain: tls-acme-dns01
#include "acme/keys.hpp"

#include <openssl/bio.h>
#include <openssl/bn.h>
#include <openssl/core_names.h>
#include <openssl/ecdsa.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/x509.h>
#include <openssl/x509v3.h>

#include <algorithm>
#include <array>
#include <vector>

#include "lapilli/crypto.hpp"

namespace ostiarius::acme {

namespace {

constexpr std::size_t kMaxPemBytes = 256 * 1024;
constexpr unsigned kRsaBits = 2048;
constexpr std::int64_t kDayMs = 86'400'000;

template <auto Free>
struct Deleter {
    template <class T>
    void operator()(T* value) const {
        Free(value);
    }
};
using Bio = std::unique_ptr<BIO, Deleter<BIO_free>>;
using Bignum = std::unique_ptr<BIGNUM, Deleter<BN_free>>;
using DigestContext = std::unique_ptr<EVP_MD_CTX, Deleter<EVP_MD_CTX_free>>;
using Pkey = std::unique_ptr<EVP_PKEY, Deleter<EVP_PKEY_free>>;
using Request = std::unique_ptr<X509_REQ, Deleter<X509_REQ_free>>;
using Certificate = std::unique_ptr<X509, Deleter<X509_free>>;
using Extension = std::unique_ptr<X509_EXTENSION, Deleter<X509_EXTENSION_free>>;
using Signature = std::unique_ptr<ECDSA_SIG, Deleter<ECDSA_SIG_free>>;
using Name = std::unique_ptr<X509_NAME, Deleter<X509_NAME_free>>;
using Time = std::unique_ptr<ASN1_TIME, Deleter<ASN1_TIME_free>>;

struct Curve {
    std::string_view group;
    std::string_view name;
    std::string_view algorithm;
    const EVP_MD* (*digest)();
    std::size_t field_bytes;
};
constexpr std::array<Curve, 3> kCurves = {{{"prime256v1", "P-256", "ES256", EVP_sha256, 32},
                                           {"secp384r1", "P-384", "ES384", EVP_sha384, 48},
                                           {"secp521r1", "P-521", "ES512", EVP_sha512, 66}}};

template <class T>
T check(T value, const char* what) {
    if (!value) throw KeyError(what);
    return value;
}

Bio read_only(std::string_view text) {
    if (text.size() > kMaxPemBytes) throw KeyError("PEM が大きすぎます");
    return Bio(check(BIO_new_mem_buf(text.data(), static_cast<int>(text.size())), "BIO_new_mem_buf に失敗"));
}

std::string big_endian(const BIGNUM* value, std::size_t size) {
    std::string out(size, '\0');
    if (BN_bn2binpad(value, reinterpret_cast<unsigned char*>(out.data()), static_cast<int>(size)) < 0) throw KeyError("鍵の値を書けません");
    return out;
}

std::string public_number(const EVP_PKEY* key, const char* name, std::size_t size = 0) {
    BIGNUM* raw = nullptr;
    if (EVP_PKEY_get_bn_param(key, name, &raw) != 1) throw KeyError("公開鍵を読めません");
    const Bignum value(raw);
    return lapilli::crypto::base64url_encode(big_endian(value.get(), size ? size : static_cast<std::size_t>(BN_num_bytes(value.get()))));
}

const Curve& curve_of(const EVP_PKEY* key) {
    std::array<char, 64> group{};
    std::size_t length = 0;
    if (EVP_PKEY_get_utf8_string_param(key, OSSL_PKEY_PARAM_GROUP_NAME, group.data(), group.size(), &length) == 1) {
        for (const auto& curve : kCurves) {
            if (curve.group == std::string_view(group.data(), length)) return curve;
        }
    }
    throw KeyError("Unable to parse key information, unknown format");
}

/** DER の ECDSA 署名を、JWS が使う固定長の r ‖ s にする。 */
std::string fixed_signature(const std::string& der, std::size_t field_bytes) {
    const auto* data = reinterpret_cast<const unsigned char*>(der.data());
    const Signature signature(check(d2i_ECDSA_SIG(nullptr, &data, static_cast<long>(der.size())), "署名を読めません"));
    return big_endian(ECDSA_SIG_get0_r(signature.get()), field_bytes) + big_endian(ECDSA_SIG_get0_s(signature.get()), field_bytes);
}

/** 設定の文字列を OpenSSL の書式として読ませないよう、値を直接組み立てる。 */
Extension subject_alt_name(const std::string& hostname) {
    using Names = std::unique_ptr<GENERAL_NAMES, Deleter<GENERAL_NAMES_free>>;
    const Names names(check(GENERAL_NAMES_new(), "GENERAL_NAMES_new に失敗"));
    GENERAL_NAME* name = check(GENERAL_NAME_new(), "GENERAL_NAME_new に失敗");
    ASN1_IA5STRING* text = ASN1_IA5STRING_new();
    const bool is_set = text && ASN1_STRING_set(text, hostname.data(), static_cast<int>(hostname.size())) == 1;
    GENERAL_NAME_set0_value(name, GEN_DNS, text);
    if (sk_GENERAL_NAME_push(names.get(), name) == 0) {
        GENERAL_NAME_free(name);
        throw KeyError("CSR を作れません");
    }
    if (!is_set) throw KeyError("CSR を作れません");
    return Extension(check(X509V3_EXT_i2d(NID_subject_alt_name, 0, names.get()), "CSR を作れません"));
}

Extension key_usage() {
    using Bits = std::unique_ptr<ASN1_BIT_STRING, Deleter<ASN1_BIT_STRING_free>>;
    constexpr int kDigitalSignature = 0;
    constexpr int kKeyEncipherment = 2;
    const Bits bits(check(ASN1_BIT_STRING_new(), "ASN1_BIT_STRING_new に失敗"));
    if (ASN1_BIT_STRING_set_bit(bits.get(), kDigitalSignature, 1) != 1 || ASN1_BIT_STRING_set_bit(bits.get(), kKeyEncipherment, 1) != 1) {
        throw KeyError("CSR を作れません");
    }
    return Extension(check(X509V3_EXT_i2d(NID_key_usage, 0, bits.get()), "CSR を作れません"));
}

void add_extensions(X509_REQ* request, const std::string& hostname) {
    using Extensions = std::unique_ptr<STACK_OF(X509_EXTENSION), decltype([](STACK_OF(X509_EXTENSION) * stack) { sk_X509_EXTENSION_free(stack); })>;
    const Extensions stack(check(sk_X509_EXTENSION_new_null(), "sk_X509_EXTENSION_new_null に失敗"));
    const Extension usage = key_usage();
    const Extension names = subject_alt_name(hostname);
    if (sk_X509_EXTENSION_push(stack.get(), usage.get()) == 0 || sk_X509_EXTENSION_push(stack.get(), names.get()) == 0 ||
        X509_REQ_add_extensions(request, stack.get()) != 1) {
        throw KeyError("CSR を作れません");
    }
}

} // namespace

struct PrivateKey::Impl {
    Pkey key;
    /** RSA なら nullptr。 */
    const Curve* curve = nullptr;
};

PrivateKey PrivateKey::generate_rsa() {
    Pkey key(check(EVP_PKEY_Q_keygen(nullptr, nullptr, "RSA", std::size_t{kRsaBits}), "RSA 鍵を作れません"));
    return PrivateKey(std::make_shared<Impl>(Impl{std::move(key), nullptr}));
}

PrivateKey PrivateKey::from_pem(std::string_view pem) {
    const Bio bio = read_only(pem);
    Pkey key(check(PEM_read_bio_PrivateKey(bio.get(), nullptr, nullptr, nullptr), "秘密鍵 PEM を読めません"));
    const int type = EVP_PKEY_get_base_id(key.get());
    if (type != EVP_PKEY_RSA && type != EVP_PKEY_EC) throw KeyError("Unable to parse key information, unknown format");
    const Curve* curve = type == EVP_PKEY_EC ? &curve_of(key.get()) : nullptr;
    return PrivateKey(std::make_shared<Impl>(Impl{std::move(key), curve}));
}

std::string PrivateKey::pem() const {
    const Bio bio(check(BIO_new(BIO_s_mem()), "BIO_new に失敗"));
    if (PEM_write_bio_PKCS8PrivateKey(bio.get(), impl_->key.get(), nullptr, nullptr, 0, nullptr, nullptr) != 1) throw KeyError("秘密鍵 PEM を書けません");
    char* data = nullptr;
    const long size = BIO_get_mem_data(bio.get(), &data);
    return std::string(data, static_cast<std::size_t>(size));
}

lapilli::Json PrivateKey::jwk() const {
    const auto* key = impl_->key.get();
    if (!impl_->curve) return {{"e", public_number(key, OSSL_PKEY_PARAM_RSA_E)}, {"kty", "RSA"}, {"n", public_number(key, OSSL_PKEY_PARAM_RSA_N)}};
    const std::size_t size = impl_->curve->field_bytes;
    return {{"crv", std::string(impl_->curve->name)},
            {"kty", "EC"},
            {"x", public_number(key, OSSL_PKEY_PARAM_EC_PUB_X, size)},
            {"y", public_number(key, OSSL_PKEY_PARAM_EC_PUB_Y, size)}};
}

std::string PrivateKey::algorithm() const { return impl_->curve ? std::string(impl_->curve->algorithm) : "RS256"; }

std::string PrivateKey::sign(std::string_view data) const {
    const DigestContext context(check(EVP_MD_CTX_new(), "EVP_MD_CTX_new に失敗"));
    const auto* bytes = reinterpret_cast<const unsigned char*>(data.data());
    const EVP_MD* digest = impl_->curve ? impl_->curve->digest() : EVP_sha256();
    std::size_t size = 0;
    if (EVP_DigestSignInit(context.get(), nullptr, digest, nullptr, impl_->key.get()) != 1 ||
        EVP_DigestSign(context.get(), nullptr, &size, bytes, data.size()) != 1) {
        throw KeyError("署名できません");
    }
    std::string out(size, '\0');
    if (EVP_DigestSign(context.get(), reinterpret_cast<unsigned char*>(out.data()), &size, bytes, data.size()) != 1) throw KeyError("署名できません");
    out.resize(size);
    return impl_->curve ? fixed_signature(out, impl_->curve->field_bytes) : out;
}

std::string PrivateKey::certificate_request(const std::string& hostname) const {
    const Request request(check(X509_REQ_new(), "X509_REQ_new に失敗"));
    const Name subject(check(X509_NAME_new(), "X509_NAME_new に失敗"));
    const auto* name = reinterpret_cast<const unsigned char*>(hostname.data());
    if (X509_REQ_set_version(request.get(), X509_REQ_VERSION_1) != 1 ||
        X509_NAME_add_entry_by_NID(subject.get(), NID_commonName, MBSTRING_UTF8, name, static_cast<int>(hostname.size()), -1, 0) != 1 ||
        X509_REQ_set_subject_name(request.get(), subject.get()) != 1 || X509_REQ_set_pubkey(request.get(), impl_->key.get()) != 1) {
        throw KeyError("CSR を作れません");
    }
    add_extensions(request.get(), hostname);
    if (X509_REQ_sign(request.get(), impl_->key.get(), EVP_sha256()) <= 0) throw KeyError("CSR に署名できません");
    unsigned char* der = nullptr;
    const int size = i2d_X509_REQ(request.get(), &der);
    if (size <= 0) throw KeyError("CSR を書けません");
    std::string out(reinterpret_cast<const char*>(der), static_cast<std::size_t>(size));
    OPENSSL_free(der);
    return out;
}

std::optional<std::int64_t> certificate_expiry(std::string_view pem) {
    if (pem.size() > kMaxPemBytes) return std::nullopt;
    const Bio bio = read_only(pem);
    const Certificate certificate(PEM_read_bio_X509(bio.get(), nullptr, nullptr, nullptr));
    const Time epoch(ASN1_TIME_set(nullptr, 0));
    int days = 0;
    int seconds = 0;
    if (!certificate || !epoch || ASN1_TIME_diff(&days, &seconds, epoch.get(), X509_get0_notAfter(certificate.get())) != 1) return std::nullopt;
    return days * kDayMs + seconds * std::int64_t{1000};
}

} // namespace ostiarius::acme
