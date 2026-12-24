// Domain: checkin-verification
#include "webauthn/authenticator_data.hpp"

#include <algorithm>

#include "webauthn/cbor.hpp"

namespace ostiarius::webauthn {
namespace {

constexpr std::size_t kFixedSize = 37;  // rpIdHash 32 + flags 1 + signCount 4

/** String や配列の要素として `[key, value]` に分解できるか (JavaScript の iterable)。 */
bool is_iterable(const cbor::Value& value) noexcept {
    using Kind = cbor::Value::Kind;
    return value.kind == Kind::map || value.kind == Kind::array || value.kind == Kind::text || value.kind == Kind::bytes;
}

/** decodeAuthenticatorExtensions: 拡張は map のはずだが、simplewebauthn は `[key, value]` に分解できれば通す。 */
bool is_extension_container(const cbor::Value& value) noexcept {
    using Kind = cbor::Value::Kind;
    switch (value.kind) {
    case Kind::map:
    case Kind::text: return true;
    case Kind::bytes: return value.data.empty();
    case Kind::array: return std::all_of(value.items.begin(), value.items.end(), is_iterable);
    default: return false;
    }
}

} // namespace

AuthenticatorData parse_authenticator_data(std::string_view data) {
    if (data.size() < kFixedSize) throw AuthenticatorDataError("Authenticator data was shorter than 37 bytes");
    const auto byte = [&](std::size_t at) { return static_cast<std::uint32_t>(static_cast<unsigned char>(data[at])); };
    AuthenticatorData out;
    out.rp_id_hash = std::string(data.substr(0, 32));
    const std::uint32_t flags = byte(32);
    out.user_present = (flags & 0x01) != 0;
    out.user_verified = (flags & 0x04) != 0;
    out.backup_eligible = (flags & 0x08) != 0;
    out.backed_up = (flags & 0x10) != 0;
    const bool attested = (flags & 0x40) != 0;
    const bool extensions = (flags & 0x80) != 0;
    out.counter = (byte(33) << 24) | (byte(34) << 16) | (byte(35) << 8) | byte(36);

    // 読み進めは「符号化し直した長さ」で行う (simplewebauthn と同じ)。冗長な符号は後ろがずれて拒否になる。
    std::size_t at = kFixedSize;
    const auto rest = [&] { return at < data.size() ? data.substr(at) : std::string_view(); };
    try {
        if (attested) {
            if (data.size() < at + 18) throw AuthenticatorDataError("Attested credential data ended early");
            at += 16;  // aaguid
            const std::size_t id_size = (byte(at) << 8) | byte(at + 1);
            at += 2 + id_size;
            // Firefox 117 は EdDSA の公開鍵で map の項目数を 1 少なく書く。その並びだけ 4 項目として読む。
            constexpr std::string_view kBadEdDsa("\xa3\x01\x63OKP\x03\x27\x20\x67"
                                                 "Ed25519",
                                                 17);
            std::string key(rest());
            if (key.starts_with(kBadEdDsa)) key[0] = static_cast<char>(0xa4);
            at += cbor::encode(cbor::decode_first(key)).size();
        }
        if (extensions) {
            const std::string encoded = cbor::encode(cbor::decode_first(rest()));
            if (!is_extension_container(cbor::decode_first(encoded))) {
                throw AuthenticatorDataError("Authenticator extensions are not a map");
            }
            at += encoded.size();
        }
    } catch (const cbor::CborError& error) {
        throw AuthenticatorDataError(error.what());
    }
    if (data.size() > at) throw AuthenticatorDataError("Leftover bytes detected while parsing authenticator data");
    return out;
}

} // namespace ostiarius::webauthn
