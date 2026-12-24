// Domain: qr-encoding
#include <cstdint>

#include "qr/qr_code.hpp"

namespace ostiarius::qr {

namespace {

void put_u32(std::string& out, std::uint32_t value) {
    for (int shift = 24; shift >= 0; shift -= 8) out.push_back(static_cast<char>((value >> shift) & 0xff));
}

std::uint32_t crc32(std::string_view data) {
    std::uint32_t crc = 0xffffffffU;
    for (const char ch : data) {
        crc ^= static_cast<unsigned char>(ch);
        for (int bit = 0; bit < 8; ++bit) crc = (crc >> 1) ^ ((crc & 1U) ? 0xedb88320U : 0U);
    }
    return ~crc;
}

std::uint32_t adler32(std::string_view data) {
    constexpr std::uint32_t kModulus = 65521;
    std::uint32_t a = 1;
    std::uint32_t b = 0;
    for (const char ch : data) {
        a = (a + static_cast<unsigned char>(ch)) % kModulus;
        b = (b + a) % kModulus;
    }
    return (b << 16) | a;
}

void put_chunk(std::string& out, std::string_view type, std::string_view data) {
    put_u32(out, static_cast<std::uint32_t>(data.size()));
    std::string body(type);
    body += data;
    out += body;
    put_u32(out, crc32(body));
}

/** 圧縮しない (stored) deflate を zlib の形で包む。 */
std::string zlib_store(std::string_view data) {
    constexpr std::size_t kMaxBlock = 65535;
    std::string out("\x78\x01", 2);
    for (std::size_t at = 0; at < data.size(); at += kMaxBlock) {
        const auto block = data.substr(at, kMaxBlock);
        const auto length = static_cast<std::uint32_t>(block.size());
        out.push_back(at + block.size() == data.size() ? '\1' : '\0');
        for (const std::uint32_t value : {length, ~length}) {
            out.push_back(static_cast<char>(value & 0xff));
            out.push_back(static_cast<char>((value >> 8) & 0xff));
        }
        out += block;
    }
    put_u32(out, adler32(data));
    return out;
}

} // namespace

std::string to_png(const QrCode& code) {
    constexpr int kMargin = 4;
    constexpr int kScale = 4;
    const int side = (code.size + kMargin * 2) * kScale;
    const auto is_dark = [&](int row, int col) {
        const int r = row / kScale - kMargin;
        const int c = col / kScale - kMargin;
        return r >= 0 && c >= 0 && r < code.size && c < code.size && code.dark(r, c);
    };
    std::string rows;
    for (int row = 0; row < side; ++row) {
        rows.push_back('\0'); // フィルタなし
        for (int col = 0; col < side; col += 8) {
            unsigned packed = 0;
            for (int bit = 0; bit < 8; ++bit) {
                if (!is_dark(row, col + bit)) packed |= 0x80U >> bit;
            }
            rows.push_back(static_cast<char>(packed));
        }
    }
    std::string header;
    put_u32(header, static_cast<std::uint32_t>(side));
    put_u32(header, static_cast<std::uint32_t>(side));
    // 1 bit・グレースケール・deflate・標準フィルタ・インターレースなし
    header += std::string("\1\0\0\0\0", 5);
    std::string out("\x89PNG\r\n\x1a\n", 8);
    put_chunk(out, "IHDR", header);
    put_chunk(out, "IDAT", zlib_store(rows));
    put_chunk(out, "IEND", {});
    return out;
}

} // namespace ostiarius::qr
