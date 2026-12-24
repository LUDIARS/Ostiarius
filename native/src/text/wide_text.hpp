// Domain: native-runtime
// @spec 段1で決めた Node 版との差
#pragma once
// Windows の UTF-16 (wchar_t) と UTF-8 の変換を、ここだけで行う (RULE_CODE_CPP §C2.13)。Windows の .cpp からだけ使う。
// 壊れた並びは Node 版と同じく U+FFFD になる。長さを int に縮めないので、長い値も切り詰めない。

#include <string>
#include <string_view>

#include "lapilli/text.hpp"

namespace ostiarius::text {

[[nodiscard]] inline std::wstring widen(std::string_view utf8) {
    static_assert(sizeof(wchar_t) == sizeof(char16_t));
    const std::u16string units = lapilli::text::to_utf16(utf8);
    return {units.begin(), units.end()};
}

[[nodiscard]] inline std::string narrow_utf8(std::wstring_view wide) {
    static_assert(sizeof(wchar_t) == sizeof(char16_t));
    const std::u16string units(wide.begin(), wide.end());
    return lapilli::text::to_utf8(units);
}

} // namespace ostiarius::text
