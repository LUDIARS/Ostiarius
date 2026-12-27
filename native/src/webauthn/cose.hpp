// Domain: checkin-verification
#pragma once
// COSE_Key (RFC 9052) の公開鍵で署名を確かめる。暗号は OpenSSL の EVP。
//
// 受ける組み合わせは Cernere の登録設定が作るものだけ:
//   ES256 (-7、EC2 / P-256)・RS256 (-257、RSA)・EdDSA (-8、OKP / Ed25519)

#include <stdexcept>
#include <string>
#include <string_view>

namespace ostiarius::webauthn {

class CoseError : public std::runtime_error {
public:
    explicit CoseError(const std::string& what) : std::runtime_error(what) {}
};

/** 署名が正しければ true。鍵が読めない・対応しない組み合わせは CoseError、署名の不一致や形の崩れは false。 */
bool verify_cose_signature(std::string_view cose_key, std::string_view data, std::string_view signature);

} // namespace ostiarius::webauthn
