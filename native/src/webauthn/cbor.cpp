// Domain: checkin-verification
#include "webauthn/cbor.hpp"

#include <bit>
#include <cmath>
#include <cstdint>
#include <limits>

#include "lapilli/budget.hpp"
#include "lapilli/text.hpp"

namespace ostiarius::webauthn::cbor {
namespace {

/** NaN の中の余りの bit は意味を持たない (JavaScript では読めず、書き戻すと何になるかも決まっていない)。 */
double without_nan_payload(double value) { return std::isnan(value) ? std::numeric_limits<double>::quiet_NaN() : value; }


// COSE_Key は 5 項目・深さ 1、拡張出力も数項目・深さ 2〜3 なので、これで足りる。
constexpr lorica::budget_limits kLimits{64 * 1024, 4096, lapilli::unlimited, 16};

constexpr double kMaxSafeInteger = 9007199254740991.0;

using Kind = Value::Kind;

/** 項目と、それが占めると数えた長さ。byte string は宣言した長さを数えるので、入力の残りより大きいことがある。 */
struct Decoded {
    Value value;
    std::uint64_t consumed = 0;
};

struct Length {
    std::uint64_t value = 0;
    std::uint64_t consumed = 0;
};

class Decoder {
public:
    explicit Decoder(std::string_view input) : input_(input), budget_(kLimits, "CBOR") { budget_.charge(input.size()); }

    Decoded next(std::uint64_t index, std::size_t depth) {
        if (index >= input_.size()) throw CborError("CBOR stream ended before tag value");
        budget_.charge(0, 1);
        budget_.depth(depth);
        const auto byte = static_cast<unsigned char>(input_[static_cast<std::size_t>(index)]);
        const unsigned argument = byte & 0x1f;
        switch (byte >> 5) {
        case 0: {
            const Length n = length(argument, index);
            return {number(static_cast<double>(n.value)), n.consumed};
        }
        case 1: {
            const Length n = length(argument, index);
            return {number(-static_cast<double>(n.value) - 1), n.consumed};
        }
        case 2: return string(argument, index, Kind::bytes);
        case 3: return string(argument, index, Kind::text);
        case 4: return array(argument, index, depth);
        case 5: return map(argument, index, depth);
        case 6: {
            const Length tag = length(argument, index);
            Decoded inner = next(index + tag.consumed, depth + 1);
            Decoded out;
            out.value.kind = Kind::tag;
            out.value.number = static_cast<double>(tag.value);
            out.value.items.push_back(std::move(inner.value));
            out.consumed = tag.consumed + inner.consumed;
            return out;
        }
        default: return simple(argument, index);
        }
    }

private:
    static Value number(double value) {
        Value out;
        out.kind = Kind::number;
        out.number = value;
        return out;
    }

    std::uint64_t big_endian(std::uint64_t at, unsigned size) const {
        if (input_.size() < size || at > input_.size() - size) throw CborError("CBOR stream ended early");
        std::uint64_t out = 0;
        for (unsigned i = 0; i < size; ++i) {
            out = (out << 8) | static_cast<unsigned char>(input_[static_cast<std::size_t>(at) + i]);
        }
        return out;
    }

    /** decodeLength: 24 未満を長い形で書いたもの、2^53 以上、不定長は受けない (24 以上の冗長な幅は受ける)。 */
    Length length(unsigned argument, std::uint64_t index) const {
        if (argument < 24) return {argument, 1};
        if (argument <= 27) {
            const unsigned size = 1U << (argument - 24);
            const std::uint64_t value = big_endian(index + 1, size);
            if (value >= 24 && value <= static_cast<std::uint64_t>(kMaxSafeInteger)) return {value, 1 + size};
        }
        throw CborError("Length not supported or not well formed");
    }

    Decoded string(unsigned argument, std::uint64_t index, Kind kind) const {
        const Length n = length(argument, index);
        // ArrayBuffer#slice と同じく、足りなければ短いまま返す。読み進める長さは宣言どおり。
        const std::uint64_t start = index + n.consumed;
        std::string_view data;
        if (start < input_.size()) {
            data = input_.substr(static_cast<std::size_t>(start));
            if (n.value < data.size()) data = data.substr(0, static_cast<std::size_t>(n.value));
        }
        Decoded out;
        out.value.kind = kind;
        if (kind == Kind::text) {
            // TextDecoder: 先頭の BOM を落とし、壊れた並びは U+FFFD にする。
            if (data.starts_with("\xEF\xBB\xBF")) data.remove_prefix(3);
            out.value.data = lapilli::text::sanitize_utf8(data);
        } else {
            out.value.data = std::string(data);
        }
        out.consumed = n.consumed + n.value;
        return out;
    }

    /** index から数えて consumed だけ進んだ後に、まだ入力が残っているか。 */
    bool has_more(std::uint64_t index, std::uint64_t consumed) const noexcept {
        return index < input_.size() && consumed < input_.size() - index;
    }

    Decoded array(unsigned argument, std::uint64_t index, std::size_t depth) {
        const Length n = length(argument, index);
        Decoded out;
        out.value.kind = Kind::array;
        out.consumed = n.consumed;
        for (std::uint64_t i = 0; i < n.value; ++i) {
            if (!has_more(index, out.consumed)) throw CborError("array is not supported or well formed");
            Decoded item = next(index + out.consumed, depth + 1);
            out.value.items.push_back(std::move(item.value));
            out.consumed += item.consumed;
        }
        return out;
    }

    static bool same_key(const Value& a, const Value& b) noexcept {
        if (a.kind != b.kind) return false;
        if (a.kind == Kind::text) return a.data == b.data;
        return a.number == b.number || (std::isnan(a.number) && std::isnan(b.number));
    }

    Decoded map(unsigned argument, std::uint64_t index, std::size_t depth) {
        constexpr const char* kError = "Map is not supported or well formed";
        const Length n = length(argument, index);
        Decoded out;
        out.value.kind = Kind::map;
        out.consumed = n.consumed;
        auto& items = out.value.items;
        for (std::uint64_t i = 0; i < n.value; ++i) {
            if (!has_more(index, out.consumed)) throw CborError(kError);
            Decoded key = next(index + out.consumed, depth + 1);
            out.consumed += key.consumed;
            if (!has_more(index, out.consumed)) throw CborError(kError);
            if (key.value.kind != Kind::text && key.value.kind != Kind::number) throw CborError(kError);
            for (std::size_t k = 0; k < items.size(); k += 2) {
                if (same_key(items[k], key.value)) throw CborError(kError);
            }
            Decoded value = next(index + out.consumed, depth + 1);
            out.consumed += value.consumed;
            items.push_back(std::move(key.value));
            items.push_back(std::move(value.value));
        }
        return out;
    }

    Decoded simple(unsigned argument, std::uint64_t index) const {
        Decoded out;
        out.consumed = 1;
        switch (argument) {
        case 20:
        case 21:
            out.value.kind = Kind::boolean;
            out.value.boolean = argument == 21;
            return out;
        case 22: out.value.kind = Kind::null; return out;
        case 23: return out;
        case 25: {
            // 半精度は無限大と NaN だけを受ける (tiny-cbor と同じ)。
            const std::uint64_t bits = big_endian(index + 1, 2);
            if (bits == 0x7c00) return {number(std::numeric_limits<double>::infinity()), 3};
            if (bits == 0x7e00) return {number(std::numeric_limits<double>::quiet_NaN()), 3};
            if (bits == 0xfc00) return {number(-std::numeric_limits<double>::infinity()), 3};
            throw CborError("Float16 data is unsupported");
        }
        case 26:
            return {number(without_nan_payload(std::bit_cast<float>(static_cast<std::uint32_t>(big_endian(index + 1, 4))))), 5};
        case 27: return {number(without_nan_payload(std::bit_cast<double>(big_endian(index + 1, 8)))), 9};
        default: throw CborError("Unsupported or not well formed");
        }
    }

    std::string_view input_;
    lapilli::Budget budget_;
};

void put_big_endian(std::string& out, std::uint64_t value, unsigned size) {
    for (unsigned i = size; i-- > 0;) out.push_back(static_cast<char>((value >> (8 * i)) & 0xff));
}

void put_length(std::string& out, unsigned major, std::uint64_t argument) {
    const unsigned head = major << 5;
    if (argument <= 23) {
        out.push_back(static_cast<char>(head | static_cast<unsigned>(argument)));
    } else if (argument <= 0xff) {
        out.push_back(static_cast<char>(head | 24));
        put_big_endian(out, argument, 1);
    } else if (argument <= 0xffff) {
        out.push_back(static_cast<char>(head | 25));
        put_big_endian(out, argument, 2);
    } else if (argument <= 0xffffffffULL) {
        out.push_back(static_cast<char>(head | 26));
        put_big_endian(out, argument, 4);
    } else {
        out.push_back(static_cast<char>(head | 27));
        put_big_endian(out, argument, 8);
    }
}

void put_number(std::string& out, double value) {
    if (std::isfinite(value) && std::trunc(value) == value && std::fabs(value) <= kMaxSafeInteger) {
        if (value < 0) {
            put_length(out, 1, static_cast<std::uint64_t>(-value) - 1);
        } else {
            put_length(out, 0, static_cast<std::uint64_t>(value));
        }
        return;
    }
    // 範囲外の double を float にするのは未定義なので、有限なら大きさを先に見る。
    const bool fits = !std::isfinite(value) || (std::fabs(value) <= std::numeric_limits<float>::max() &&
                                                static_cast<double>(static_cast<float>(value)) == value);
    if (fits) {
        const float narrow = static_cast<float>(value);
        out.push_back(static_cast<char>(0xfa));
        put_big_endian(out, std::bit_cast<std::uint32_t>(narrow), 4);
    } else {
        out.push_back(static_cast<char>(0xfb));
        put_big_endian(out, std::bit_cast<std::uint64_t>(value), 8);
    }
}

void put_value(std::string& out, const Value& value) {
    switch (value.kind) {
    case Kind::undefined: out.push_back(static_cast<char>(0xf7)); return;
    case Kind::null: out.push_back(static_cast<char>(0xf6)); return;
    case Kind::boolean: out.push_back(static_cast<char>(value.boolean ? 0xf5 : 0xf4)); return;
    case Kind::number: put_number(out, value.number); return;
    case Kind::bytes:
        put_length(out, 2, value.data.size());
        out += value.data;
        return;
    case Kind::text:
        // tiny-cbor は長さに String#length (UTF-16 の単位数) を書く。非 ASCII では UTF-8 の長さとずれる。
        put_length(out, 3, lapilli::text::js_length(value.data));
        out += value.data;
        return;
    case Kind::array: put_length(out, 4, value.items.size()); break;
    case Kind::map: put_length(out, 5, value.items.size() / 2); break;
    case Kind::tag: put_length(out, 6, static_cast<std::uint64_t>(value.number)); break;
    }
    for (const Value& item : value.items) put_value(out, item);
}

} // namespace

const Value* Value::get(double key) const noexcept {
    if (kind != Kind::map) return nullptr;
    for (std::size_t i = 0; i + 1 < items.size(); i += 2) {
        if (items[i].is_number(key)) return &items[i + 1];
    }
    return nullptr;
}

Value decode_first(std::string_view input) {
    if (input.empty()) throw CborError("No data");
    try {
        return Decoder(input).next(0, 0).value;
    } catch (const lapilli::BudgetExceeded& error) {
        throw CborError(error.what());
    }
}

std::string encode(const Value& value) {
    std::string out;
    put_value(out, value);
    return out;
}

} // namespace ostiarius::webauthn::cbor
