// Domain: attestation-signing
#include "attestation/key_store.hpp"

#include "config/private_file.hpp"
#include "lapilli/fs.hpp"
#include "lapilli/text.hpp"

namespace ostiarius::attestation {

namespace {

constexpr std::size_t kMaxKeyFileBytes = 16 * 1024;

GatewayKeyPair pair_of(GatewayKey key, KeySource source) {
    std::string pem = key.public_key_pem();
    return {std::move(key), std::move(pem), source};
}

} // namespace

std::string_view to_string(KeySource source) noexcept {
    switch (source) {
    case KeySource::env: return "env";
    case KeySource::file: return "file";
    case KeySource::generated: return "generated";
    }
    return "generated";
}

GatewayKeyPair load_or_create_key_pair(std::string_view private_key_pem, const std::filesystem::path& key_path) {
    const std::string from_env = lapilli::text::js_trim(private_key_pem);
    if (!from_env.empty()) return pair_of(GatewayKey::from_private_pem(from_env), KeySource::env);
    if (std::filesystem::exists(key_path)) {
        return pair_of(GatewayKey::from_private_pem(lapilli::fs::read_file_or_throw(key_path, kMaxKeyFileBytes)), KeySource::file);
    }
    auto key = GatewayKey::generate();
    config::write_private_file(key_path, key.private_key_pem());
    return pair_of(std::move(key), KeySource::generated);
}

} // namespace ostiarius::attestation
