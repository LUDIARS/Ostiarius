// Domain: checkin-verification
#pragma once
// WebAuthn が使う範囲の CBOR (RFC 8949)。@simplewebauthn/server が使う @levischuck/tiny-cbor 0.2.11 と同じ値・同じ拒否。
//
// tiny-cbor は値を JavaScript の値にして持ち、authenticatorData の読み進めは「読んだ項目を符号化し直した長さ」で行う。
// そこで C++ 側も同じ形 (数はすべて double、文字列は UTF-8 に直したもの) で持ち、符号化も移してある。
// 入力は Lorica の budget で大きさ・項目数・入れ子の深さを抑える (Node 版には無い上限。cbor.cpp の kLimits)。

#include <cstddef>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace ostiarius::webauthn::cbor {

class CborError : public std::runtime_error {
public:
    explicit CborError(const std::string& what) : std::runtime_error(what) {}
};

struct Value {
    enum class Kind { undefined, null, boolean, number, bytes, text, array, map, tag };
    Kind kind = Kind::undefined;
    bool boolean = false;
    /** number の値、または tag の番号。整数も double で持つ (JavaScript の数と同じ。2^53 を超える整数は読まない)。 */
    double number = 0;
    /** bytes の中身、または text の UTF-8。 */
    std::string data;
    /** array の要素、map の key・value の並び (2 個ずつ)、tag の中身 (1 個)。 */
    std::vector<Value> items;

    /** map から数の key を引く (Map#get)。map でないか、無ければ nullptr。 */
    const Value* get(double key) const noexcept;
    bool is_number(double expected) const noexcept { return kind == Kind::number && number == expected; }
};

/** 先頭の 1 項目だけを読む (後ろの余りは見ない)。壊れているか上限を超えたら CborError。 */
Value decode_first(std::string_view input);

/** tiny-cbor の encodeCBOR。整数は最短、浮動小数は float32 で表せれば 5 バイト。 */
std::string encode(const Value& value);

} // namespace ostiarius::webauthn::cbor
