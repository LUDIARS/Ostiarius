// Domain: tls-acme-dns01
#pragma once
// ACME で使う鍵・CSR・証明書 (OpenSSL)。acme-client (npm) の crypto と、server/acme/renewal.ts の証明書の読み取りに当たる。

#include <cstdint>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>

#include "lapilli/json.hpp"

namespace ostiarius::acme {

class KeyError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

/** RSA か ECDSA (P-256・P-384・P-521) の秘密鍵。 */
class PrivateKey {
public:
    /** acme-client の createPrivateRsaKey() と同じ RSA 2048。 */
    static PrivateKey generate_rsa();
    static PrivateKey from_pem(std::string_view pem);

    /** PKCS#8 */
    std::string pem() const;
    /** 公開鍵の JWK。キーは名前順 (thumbprint の決まり)。 */
    lapilli::Json jwk() const;
    /** JWS の alg。 */
    std::string algorithm() const;
    /** JWS の署名 (ECDSA は r ‖ s)。 */
    std::string sign(std::string_view data) const;
    /** hostname だけを名乗る PKCS#10 (DER)。 */
    std::string certificate_request(const std::string& hostname) const;

private:
    struct Impl;
    explicit PrivateKey(std::shared_ptr<Impl> impl) : impl_(std::move(impl)) {}
    std::shared_ptr<Impl> impl_;
};

/** PEM の先頭の証明書の期限 (epoch ms)。読めなければ nullopt。 */
std::optional<std::int64_t> certificate_expiry(std::string_view pem);

} // namespace ostiarius::acme
