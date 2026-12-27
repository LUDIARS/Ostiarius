// Domain: qr-encoding
#pragma once
// QR コードの符号化 (自前)。Node 版が使う `qrcode` (npm 1.5.4) と同じ区切り方・版・マスクを選ぶので、
// 同じ文字列から同じ模様になる (scripts/native/qr-fixtures.ts の答えと突き合わせる)。
// 使うのは誤り訂正レベル M と、版・マスクの自動選択だけ。漢字モードは使わない (qrcode の既定と同じ)。

#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace ostiarius::qr {

/** 空の文字列、または QR コードに入り切らない長さ。 */
class QrError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

struct QrCode {
    int version = 0;
    int mask = 0;
    /** 1 辺のモジュール数 (version * 4 + 17)。 */
    int size = 0;
    /** 行優先。1 が黒。 */
    std::vector<std::uint8_t> modules;

    bool dark(int row, int col) const { return modules[static_cast<std::size_t>(row * size + col)] != 0; }
};

/** text は UTF-8。 */
QrCode encode(std::string_view text);

/** `toString(text, { type: 'svg' })` と同じ文字列 (余白 4、黒と白)。 */
std::string to_svg(const QrCode& code);

/** `toBuffer(text, { type: 'png' })` と同じ画素の PNG (余白 4、1 モジュール 4 画素)。色は黒と白だけなので 1 bit の
 *  グレースケールで書く (圧縮しない deflate。バイト列は Node 版と違うが、復号した画素は同じ)。 */
std::string to_png(const QrCode& code);

} // namespace ostiarius::qr
