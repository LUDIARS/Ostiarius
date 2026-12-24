// Domain: attestation-signing
#pragma once
// OpenSSL へ渡すバイト列と長さ。char と unsigned char の読み替えと int への変換を、ここだけで行う (RULE_CODE_CPP §C2.5 / §C2.6)。

#include <cstddef>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>

namespace ostiarius::crypto {

[[nodiscard]] inline const unsigned char* openssl_bytes(std::string_view text) noexcept {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): char と unsigned char のバイト列の読み替え (§C2.5)
    return reinterpret_cast<const unsigned char*>(text.data());
}

[[nodiscard]] inline unsigned char* openssl_bytes(std::string& text) noexcept {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): char と unsigned char のバイト列の読み替え (§C2.5)
    return reinterpret_cast<unsigned char*>(text.data());
}

/** OpenSSL の int の長さ。収まらない長さは切り詰めずに std::length_error。 */
[[nodiscard]] inline int openssl_length(std::size_t size) {
    if (size > static_cast<std::size_t>(std::numeric_limits<int>::max())) throw std::length_error("value is too large for OpenSSL");
    return static_cast<int>(size);
}

} // namespace ostiarius::crypto
