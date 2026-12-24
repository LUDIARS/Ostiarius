// Domain: checkin-verification
#include "webauthn/base64.hpp"

#include <algorithm>
#include <cstdint>

#include "lapilli/crypto.hpp"
#include "lapilli/text.hpp"

namespace ostiarius::webauthn {
namespace {

/** base64url の値。字母でなければ -1。 */
int url_value(std::uint32_t c) noexcept {
    if (c >= 'A' && c <= 'Z') return static_cast<int>(c - 'A');
    if (c >= 'a' && c <= 'z') return static_cast<int>(c - 'a') + 26;
    if (c >= '0' && c <= '9') return static_cast<int>(c - '0') + 52;
    if (c == '-') return 62;
    if (c == '_') return 63;
    return -1;
}

int either_value(std::uint32_t c) noexcept {
    if (c == '+') return 62;
    if (c == '/') return 63;
    return url_value(c);
}

} // namespace

std::string node_base64_decode(std::string_view text) {
    std::string out;
    out.reserve(text.size() / 4 * 3 + 3);
    std::uint32_t bits = 0;
    int count = 0;
    for (const char ch : text) {
        const auto c = static_cast<unsigned char>(ch);
        if (c == '=') break;
        const int value = either_value(c);
        if (value < 0) continue;
        bits = (bits << 6) | static_cast<std::uint32_t>(value);
        count += 6;
        if (count >= 8) {
            count -= 8;
            out.push_back(static_cast<char>((bits >> count) & 0xff));
        }
    }
    return out;
}

std::string hexagon_base64url_decode(std::string_view utf8) {
    // 位置と長さは JavaScript の文字列と同じく UTF-16 の単位で数える。
    const std::u16string text = lapilli::text::to_utf16(utf8);
    const std::size_t len = text.size();
    std::size_t quarters = len * 3;
    std::size_t padding = 0;
    if (len >= 1 && text[len - 1] == u'=') padding = len >= 2 && text[len - 2] == u'=' ? 2 : 1;
    quarters = quarters > padding * 4 ? quarters - padding * 4 : 0;
    const std::size_t size = quarters / 4;
    std::string out(size, '\0');
    const auto at = [&](std::size_t i) -> unsigned {
        return i < len ? static_cast<unsigned>(std::max(url_value(text[i]), 0)) : 0U;
    };
    std::size_t p = 0;
    const auto put = [&](unsigned value) {
        if (p < size) out[p] = static_cast<char>(value & 0xff);
        ++p;
    };
    for (std::size_t i = 0; i < len; i += 4) {
        const unsigned a = at(i);
        const unsigned b = at(i + 1);
        const unsigned c = at(i + 2);
        const unsigned d = at(i + 3);
        put((a << 2) | (b >> 4));
        put(((b & 15) << 4) | (c >> 2));
        put(((c & 3) << 6) | d);
    }
    return out;
}

bool is_base64url(std::string_view text) noexcept {
    return std::all_of(text.begin(), text.end(),
                       [](char ch) { return ch == '=' || url_value(static_cast<unsigned char>(ch)) >= 0; });
}

std::string trim_padding(std::string_view text) {
    std::string out(text);
    std::erase(out, '=');
    return out;
}

bool is_canonical_base64url(std::string_view text) {
    return !text.empty() && lapilli::crypto::base64url_decode(text).has_value();
}

std::optional<lapilli::Json> parse_client_data(std::string_view text) {
    if (text.starts_with("\xEF\xBB\xBF")) return std::nullopt;
    return lapilli::json::try_parse(lapilli::text::sanitize_utf8(text));
}

} // namespace ostiarius::webauthn
