// Domain: attestation-signing
#pragma once
// server/attestation-key.ts の移植。ゲートウェイの署名鍵 (Ed25519) の供給と保存。
//   1. 本番: OSTIARIUS_PRIVATE_KEY (PKCS#8 PEM)。あれば最優先で、ファイルは見ない。
//   2. dev: OSTIARIUS_KEY_PATH の平文 PKCS#8 PEM。無ければ作って保存する (0600)。

#include <filesystem>
#include <string>
#include <string_view>

#include "attestation/attestation.hpp"

namespace ostiarius::attestation {

enum class KeySource { env, file, generated };
/** 起動ログの `key source=` に出す名前。 */
std::string_view to_string(KeySource source) noexcept;

struct GatewayKeyPair {
    GatewayKey key;
    /** SPKI PEM。Aedilis が gateway_registry に登録する値。 */
    std::string public_key_pem;
    KeySource source;
};

/** 読めない・Ed25519 でなければ KeyError。 */
GatewayKeyPair load_or_create_key_pair(std::string_view private_key_pem, const std::filesystem::path& key_path);

} // namespace ostiarius::attestation
