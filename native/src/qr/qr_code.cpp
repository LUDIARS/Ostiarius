// Domain: qr-encoding
#include "qr/qr_code.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <optional>

#include "lapilli/text.hpp"

namespace ostiarius::qr {

namespace {

constexpr int kMaxVersion = 40;

/** 版ごとの総コード語数。 */
constexpr std::array<int, 40> kTotalCodewords = {
    26, 44, 70, 100, 134, 172, 196, 242, 292, 346, 404, 466, 532, 581, 655, 733, 815, 901, 991, 1085,
    1156, 1258, 1364, 1474, 1588, 1706, 1828, 1921, 2051, 2185, 2323, 2465, 2611, 2761, 2876, 3034, 3196, 3362, 3532, 3706,
};
/** 誤り訂正レベル M のブロック数。 */
constexpr std::array<int, 40> kBlocks = {
    1, 1, 1, 2, 2, 4, 4, 4, 5, 5, 5, 8, 9, 9, 10, 10, 11, 13, 14, 16,
    17, 17, 18, 20, 21, 23, 25, 26, 28, 29, 31, 33, 35, 37, 38, 40, 43, 45, 47, 49,
};
/** 誤り訂正レベル M の訂正コード語数。 */
constexpr std::array<int, 40> kEcCodewords = {
    10, 16, 26, 36, 48, 64, 72, 88, 110, 130, 150, 176, 198, 216, 240, 280, 308, 338, 364, 416,
    442, 476, 504, 560, 588, 644, 700, 728, 784, 812, 868, 924, 980, 1036, 1064, 1120, 1204, 1260, 1316, 1372,
};

int total_codewords(int version) { return kTotalCodewords[static_cast<std::size_t>(version - 1)]; }
int ec_codewords(int version) { return kEcCodewords[static_cast<std::size_t>(version - 1)]; }
int block_count(int version) { return kBlocks[static_cast<std::size_t>(version - 1)]; }
int data_bits(int version) { return (total_codewords(version) - ec_codewords(version)) * 8; }

// --- 区切り (numeric / alphanumeric / byte) -------------------------------------------------------

enum class Mode { numeric = 1, alphanumeric = 2, byte = 4 };

constexpr std::string_view kAlphanumeric = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ $%*+-./:";

struct Segment {
    std::string data;
    Mode mode = Mode::byte;
    /** その方式での長さ (文字数、byte はバイト数)。 */
    int length() const { return static_cast<int>(data.size()); }
};

Mode mode_of(char c) {
    if (c >= '0' && c <= '9') return Mode::numeric;
    return kAlphanumeric.find(c) != std::string_view::npos ? Mode::alphanumeric : Mode::byte;
}

int count_bits(Mode mode, int version) {
    const std::size_t at = version < 10 ? 0 : version < 27 ? 1 : 2;
    switch (mode) {
    case Mode::numeric: return std::array{10, 12, 14}[at];
    case Mode::alphanumeric: return std::array{9, 11, 13}[at];
    case Mode::byte: break;
    }
    return std::array{8, 16, 16}[at];
}

int payload_bits(Mode mode, int length) {
    switch (mode) {
    case Mode::numeric: return 10 * (length / 3) + (length % 3 ? (length % 3) * 3 + 1 : 0);
    case Mode::alphanumeric: return 11 * (length / 2) + 6 * (length % 2);
    case Mode::byte: break;
    }
    return length * 8;
}

/** 同じ方式の文字が続くところで切る。 */
std::vector<Segment> raw_split(std::string_view text) {
    std::vector<Segment> out;
    for (const char c : text) {
        const Mode mode = mode_of(c);
        if (out.empty() || out.back().mode != mode) out.push_back({{}, mode});
        out.back().data.push_back(c);
    }
    return out;
}

/** 1 区切りだけのときの容量 (qrcode の getCapacity と同じ丸め)。 */
int capacity(int version, Mode mode) {
    const double usable = data_bits(version) - count_bits(mode, version) - 4;
    switch (mode) {
    case Mode::numeric: return static_cast<int>(std::floor(usable / 10 * 3));
    case Mode::alphanumeric: return static_cast<int>(std::floor(usable / 11 * 2));
    case Mode::byte: break;
    }
    return static_cast<int>(std::floor(usable / 8));
}

std::optional<int> best_version(const std::vector<Segment>& segments) {
    for (int version = 1; version <= kMaxVersion; ++version) {
        if (segments.size() == 1) {
            if (segments[0].length() <= capacity(version, segments[0].mode)) return version;
            continue;
        }
        int bits = 0;
        for (const auto& segment : segments) bits += count_bits(segment.mode, version) + 4 + payload_bits(segment.mode, segment.length());
        if (bits <= data_bits(version)) return version;
    }
    return std::nullopt;
}

/** 区切りごとに使える方式 (下の方式は上の方式でも書ける)。 */
std::vector<Mode> candidate_modes(Mode mode) {
    switch (mode) {
    case Mode::numeric: return {Mode::numeric, Mode::alphanumeric, Mode::byte};
    case Mode::alphanumeric: return {Mode::alphanumeric, Mode::byte};
    case Mode::byte: break;
    }
    return {Mode::byte};
}

struct Node {
    Mode mode = Mode::byte;
    int length = 0;
    /** 同じ方式が続いたときの、それまでの長さ (qrcode の lastCount。辺を張りながら書き換わる)。 */
    int run_length = 0;
    /** 前の組の各ノードからの重み。 */
    std::vector<int> cost_from;
    // Dijkstra の状態
    std::optional<int> best;
    std::size_t previous = 0;
};

/** 方式の並びの最短路 (dijkstrajs と同じ順に調べるので、同点のときの選び方も同じ)。 */
std::vector<Segment> optimize(const std::vector<Segment>& raw, int version) {
    std::vector<std::vector<Node>> groups;
    for (std::size_t i = 0; i < raw.size(); ++i) {
        groups.emplace_back();
        for (const Mode mode : candidate_modes(raw[i].mode)) {
            Node node{mode, raw[i].length(), 0, {}, std::nullopt, 0};
            const int fresh = payload_bits(mode, node.length) + 4 + count_bits(mode, version);
            if (i == 0) {
                node.cost_from.push_back(fresh);
            } else {
                for (auto& before : groups[i - 1]) {
                    if (before.mode == mode) {
                        node.cost_from.push_back(payload_bits(mode, before.run_length + node.length) - payload_bits(mode, before.run_length));
                        before.run_length += node.length;
                    } else {
                        before.run_length = node.length;
                        node.cost_from.push_back(fresh);
                    }
                }
            }
            groups[i].push_back(std::move(node));
        }
    }

    struct Open {
        std::size_t group;  // 0 = start、n + 1 = end
        std::size_t index;
        int cost;
    };
    std::vector<Open> open{{0, 0, 0}};
    std::optional<int> end_cost;
    std::size_t end_previous = 0;
    while (!open.empty()) {
        const Open at = open.front();
        open.erase(open.begin());
        const auto push = [&](std::size_t group, std::size_t index, int cost) {
            const auto after = std::upper_bound(open.begin(), open.end(), cost, [](int value, const Open& item) { return value < item.cost; });
            open.insert(after, {group, index, cost});
        };
        if (at.group == groups.size()) {
            if (!end_cost || *end_cost > at.cost) {
                end_cost = at.cost;
                end_previous = at.index;
            }
            continue;
        }
        for (std::size_t j = 0; j < groups[at.group].size(); ++j) {
            auto& next = groups[at.group][j];
            const int cost = at.cost + next.cost_from[at.index];
            if (next.best && *next.best <= cost) continue;
            next.best = cost;
            next.previous = at.index;
            push(at.group + 1, j, cost);
        }
    }

    std::vector<Mode> chosen(raw.size());
    std::size_t index = end_previous;
    for (std::size_t i = raw.size(); i-- > 0;) {
        chosen[i] = groups[i][index].mode;
        index = groups[i][index].previous;
    }
    std::vector<Segment> out;
    for (std::size_t i = 0; i < raw.size(); ++i) {
        if (!out.empty() && out.back().mode == chosen[i]) out.back().data += raw[i].data;
        else out.push_back({raw[i].data, chosen[i]});
    }
    return out;
}

// --- ビット列とコード語 ---------------------------------------------------------------------------

class BitBuffer {
public:
    void put(unsigned value, int bits) {
        for (int i = bits - 1; i >= 0; --i) {
            if (length_ % 8 == 0) bytes_.push_back(0);
            if ((value >> i) & 1U) bytes_.back() = static_cast<std::uint8_t>(bytes_.back() | (0x80U >> (length_ % 8)));
            ++length_;
        }
    }
    int length() const { return length_; }
    const std::vector<std::uint8_t>& bytes() const { return bytes_; }

private:
    std::vector<std::uint8_t> bytes_;
    int length_ = 0;
};

void write_segment(BitBuffer& out, const Segment& segment) {
    const std::string_view data = segment.data;
    switch (segment.mode) {
    case Mode::numeric:
        for (std::size_t i = 0; i < data.size(); i += 3) {
            const auto group = data.substr(i, 3);
            unsigned value = 0;
            for (const char c : group) value = value * 10 + static_cast<unsigned>(c - '0');
            out.put(value, static_cast<int>(group.size()) * 3 + 1);
        }
        return;
    case Mode::alphanumeric:
        for (std::size_t i = 0; i < data.size(); i += 2) {
            const auto first = static_cast<unsigned>(kAlphanumeric.find(data[i]));
            if (i + 1 < data.size()) out.put(first * 45 + static_cast<unsigned>(kAlphanumeric.find(data[i + 1])), 11);
            else out.put(first, 6);
        }
        return;
    case Mode::byte:
        for (const char c : data) out.put(static_cast<unsigned char>(c), 8);
        return;
    }
}

/** GF(2^8) (0x11D) の積。 */
std::uint8_t gf_multiply(std::uint8_t a, std::uint8_t b) {
    unsigned result = 0;
    unsigned x = a;
    for (unsigned y = b; y != 0; y >>= 1) {
        if (y & 1U) result ^= x;
        x <<= 1;
        if (x & 0x100U) x ^= 0x11DU;
    }
    return static_cast<std::uint8_t>(result);
}

/** 生成多項式 (最高次の 1 は省く)。 */
std::vector<std::uint8_t> generator(int degree) {
    std::vector<std::uint8_t> poly(static_cast<std::size_t>(degree), 0);
    poly.back() = 1;
    std::uint8_t root = 1;
    for (int i = 0; i < degree; ++i) {
        for (std::size_t j = 0; j < poly.size(); ++j) {
            poly[j] = gf_multiply(poly[j], root);
            if (j + 1 < poly.size()) poly[j] = static_cast<std::uint8_t>(poly[j] ^ poly[j + 1]);
        }
        root = gf_multiply(root, 2);
    }
    return poly;
}

std::vector<std::uint8_t> error_correction(const std::vector<std::uint8_t>& data, const std::vector<std::uint8_t>& divisor) {
    std::vector<std::uint8_t> remainder(divisor.size(), 0);
    for (const std::uint8_t byte : data) {
        const auto factor = static_cast<std::uint8_t>(byte ^ remainder.front());
        remainder.erase(remainder.begin());
        remainder.push_back(0);
        for (std::size_t i = 0; i < divisor.size(); ++i) remainder[i] = static_cast<std::uint8_t>(remainder[i] ^ gf_multiply(divisor[i], factor));
    }
    return remainder;
}

std::vector<std::uint8_t> make_codewords(const std::vector<Segment>& segments, int version) {
    BitBuffer bits;
    for (const auto& segment : segments) {
        bits.put(static_cast<unsigned>(segment.mode), 4);
        bits.put(static_cast<unsigned>(segment.length()), count_bits(segment.mode, version));
        write_segment(bits, segment);
    }
    const int wanted = data_bits(version);
    if (bits.length() + 4 <= wanted) bits.put(0, 4);
    while (bits.length() % 8 != 0) bits.put(0, 1);
    for (int i = 0; bits.length() < wanted; ++i) bits.put(i % 2 ? 0x11U : 0xECU, 8);

    const int blocks = block_count(version);
    const int total = total_codewords(version);
    const int short_blocks = blocks - total % blocks;
    const int short_data = (total - ec_codewords(version)) / blocks;
    const auto divisor = generator(total / blocks - short_data);
    std::vector<std::vector<std::uint8_t>> data;
    std::vector<std::vector<std::uint8_t>> correction;
    auto from = bits.bytes().begin();
    for (int b = 0; b < blocks; ++b) {
        const int size = short_data + (b < short_blocks ? 0 : 1);
        data.emplace_back(from, from + size);
        from += size;
        correction.push_back(error_correction(data.back(), divisor));
    }
    std::vector<std::uint8_t> out;
    const auto interleave = [&](const std::vector<std::vector<std::uint8_t>>& parts) {
        for (std::size_t i = 0; i < parts.back().size(); ++i) {
            for (const auto& part : parts) {
                if (i < part.size()) out.push_back(part[i]);
            }
        }
    };
    interleave(data);
    interleave(correction);
    return out;
}

// --- 模様 -----------------------------------------------------------------------------------------

class Matrix {
public:
    explicit Matrix(int size) : size_(size), dark_(cells(), 0), reserved_(cells(), 0) {}

    int size() const { return size_; }
    bool get(int row, int col) const { return dark_[at(row, col)] != 0; }
    bool is_reserved(int row, int col) const { return reserved_[at(row, col)] != 0; }
    void set(int row, int col, bool dark) { dark_[at(row, col)] = dark ? 1 : 0; }
    void reserve(int row, int col, bool dark) {
        set(row, col, dark);
        reserved_[at(row, col)] = 1;
    }
    std::vector<std::uint8_t> take() && { return std::move(dark_); }

private:
    std::size_t cells() const { return static_cast<std::size_t>(size_) * static_cast<std::size_t>(size_); }
    std::size_t at(int row, int col) const { return static_cast<std::size_t>(row * size_ + col); }
    int size_;
    std::vector<std::uint8_t> dark_;
    std::vector<std::uint8_t> reserved_;
};

void draw_finder(Matrix& matrix, int row, int col) {
    for (int r = -1; r <= 7; ++r) {
        for (int c = -1; c <= 7; ++c) {
            if (row + r < 0 || row + r >= matrix.size() || col + c < 0 || col + c >= matrix.size()) continue;
            // 中心からの距離 (チェビシェフ): 0〜1 が中央の 3x3、3 が外枠。
            const int distance = std::max(std::abs(r - 3), std::abs(c - 3));
            matrix.reserve(row + r, col + c, distance <= 1 || distance == 3);
        }
    }
}

std::vector<int> alignment_positions(int version) {
    if (version == 1) return {};
    const int count = version / 7 + 2;
    const int size = version * 4 + 17;
    // qrcode: ceil((size - 13) / (2 * count - 2)) * 2。版 32 だけは表の値 (26)。
    const int step = size == 145 ? 26 : (size - 13 + 2 * count - 3) / (2 * count - 2) * 2;
    std::vector<int> out(static_cast<std::size_t>(count));
    out[0] = 6;
    for (int i = count - 1, at = size - 7; i > 0; --i, at -= step) out[static_cast<std::size_t>(i)] = at;
    return out;
}

void draw_alignment(Matrix& matrix, int version) {
    const auto positions = alignment_positions(version);
    for (const int row : positions) {
        for (const int col : positions) {
            const bool is_finder = (row == 6 && col == 6) || (row == 6 && col == positions.back()) || (row == positions.back() && col == 6);
            if (is_finder) continue;
            for (int r = -2; r <= 2; ++r) {
                for (int c = -2; c <= 2; ++c) matrix.reserve(row + r, col + c, std::max(std::abs(r), std::abs(c)) != 1);
            }
        }
    }
}

/** BCH の余りを下位に付ける。 */
int with_bch(int data, int generator_bits, int degree) {
    int remainder = data << degree;
    for (int bit = 31 - 1; bit >= degree; --bit) {
        if ((remainder >> bit) & 1) remainder ^= generator_bits << (bit - degree);
    }
    return (data << degree) | remainder;
}

void draw_version(Matrix& matrix, int version) {
    if (version < 7) return;
    const int bits = with_bch(version, 0x1F25, 12);
    for (int i = 0; i < 18; ++i) {
        const bool dark = ((bits >> i) & 1) != 0;
        const int row = i / 3;
        const int col = i % 3 + matrix.size() - 11;
        matrix.reserve(row, col, dark);
        matrix.reserve(col, row, dark);
    }
}

void draw_format(Matrix& matrix, int mask) {
    // 誤り訂正レベル M の 2 bit は 00。
    const int bits = with_bch(mask, 0x537, 10) ^ 0x5412;
    const int size = matrix.size();
    for (int i = 0; i < 15; ++i) {
        const bool dark = ((bits >> i) & 1) != 0;
        matrix.reserve(i < 6 ? i : i < 8 ? i + 1 : size - 15 + i, 8, dark);
        matrix.reserve(8, i < 8 ? size - i - 1 : i < 9 ? 15 - i : 14 - i, dark);
    }
    matrix.reserve(size - 8, 8, true);
}

void draw_data(Matrix& matrix, const std::vector<std::uint8_t>& codewords) {
    const int size = matrix.size();
    std::size_t bit = 0;
    bool is_upward = true;
    for (int right = size - 1; right > 0; right -= 2) {
        if (right == 6) --right;
        for (int step = 0; step < size; ++step) {
            const int row = is_upward ? size - 1 - step : step;
            for (int col = right; col > right - 2; --col) {
                if (matrix.is_reserved(row, col)) continue;
                const bool dark = bit / 8 < codewords.size() && ((codewords[bit / 8] >> (7 - bit % 8)) & 1) != 0;
                matrix.set(row, col, dark);
                ++bit;
            }
        }
        is_upward = !is_upward;
    }
}

bool mask_at(int mask, int i, int j) {
    switch (mask) {
    case 0: return (i + j) % 2 == 0;
    case 1: return i % 2 == 0;
    case 2: return j % 3 == 0;
    case 3: return (i + j) % 3 == 0;
    case 4: return (i / 2 + j / 3) % 2 == 0;
    case 5: return i * j % 2 + i * j % 3 == 0;
    case 6: return (i * j % 2 + i * j % 3) % 2 == 0;
    default: return (i * j % 3 + (i + j) % 2) % 2 == 0;
    }
}

void apply_mask(Matrix& matrix, int mask) {
    for (int row = 0; row < matrix.size(); ++row) {
        for (int col = 0; col < matrix.size(); ++col) {
            if (!matrix.is_reserved(row, col) && mask_at(mask, row, col)) matrix.set(row, col, !matrix.get(row, col));
        }
    }
}

/** 1 行 (または 1 列) の罰点: 同じ色が 5 つ以上続く所 (N1) と、1:1:3:1:1 の並び (N3)。 */
template <class Cell>
int line_penalty(int size, Cell cell) {
    int points = 0;
    int run = 0;
    unsigned window = 0;
    const auto close = [&] { points += run >= 5 ? 3 + run - 5 : 0; };
    for (int i = 0; i < size; ++i) {
        const bool dark = cell(i);
        if (i > 0 && dark == cell(i - 1)) {
            ++run;
        } else {
            close();
            run = 1;
        }
        window = ((window << 1) & 0x7FFU) | (dark ? 1U : 0U);
        if (i >= 10 && (window == 0x5D0U || window == 0x05DU)) points += 40;
    }
    close();
    return points;
}

int penalty(const Matrix& matrix) {
    const int size = matrix.size();
    int points = 0;
    int dark = 0;
    for (int a = 0; a < size; ++a) {
        points += line_penalty(size, [&](int b) { return matrix.get(a, b); });
        points += line_penalty(size, [&](int b) { return matrix.get(b, a); });
        for (int b = 0; b < size; ++b) {
            const bool value = matrix.get(a, b);
            dark += value ? 1 : 0;
            if (a + 1 < size && b + 1 < size && value == matrix.get(a, b + 1) && value == matrix.get(a + 1, b) && value == matrix.get(a + 1, b + 1)) points += 3;
        }
    }
    const double percent = dark * 100.0 / (size * size);
    return points + std::abs(static_cast<int>(std::ceil(percent / 5)) - 10) * 10;
}

int best_mask(Matrix& matrix) {
    int best = 0;
    int lowest = std::numeric_limits<int>::max();
    for (int mask = 0; mask < 8; ++mask) {
        draw_format(matrix, mask);
        apply_mask(matrix, mask);
        const int points = penalty(matrix);
        apply_mask(matrix, mask);
        if (points < lowest) {
            lowest = points;
            best = mask;
        }
    }
    return best;
}

} // namespace

QrCode encode(std::string_view text) {
    if (text.empty()) throw QrError("No input text");
    const auto raw = raw_split(lapilli::text::sanitize_utf8(text));
    const auto segments = optimize(raw, best_version(raw).value_or(kMaxVersion));
    const auto version = best_version(segments);
    if (!version) throw QrError("The amount of data is too big to be stored in a QR Code");

    Matrix matrix(*version * 4 + 17);
    const int size = matrix.size();
    draw_finder(matrix, 0, 0);
    draw_finder(matrix, size - 7, 0);
    draw_finder(matrix, 0, size - 7);
    for (int i = 8; i < size - 8; ++i) {
        matrix.reserve(i, 6, i % 2 == 0);
        matrix.reserve(6, i, i % 2 == 0);
    }
    draw_alignment(matrix, *version);
    draw_format(matrix, 0);
    draw_version(matrix, *version);
    draw_data(matrix, make_codewords(segments, *version));
    const int mask = best_mask(matrix);
    apply_mask(matrix, mask);
    draw_format(matrix, mask);
    return {*version, mask, size, std::move(matrix).take()};
}

std::string to_svg(const QrCode& code) {
    constexpr int kMargin = 4;
    const std::string side = std::to_string(code.size + kMargin * 2);
    std::string path;
    int skipped = 0;
    for (int row = 0; row < code.size; ++row) {
        bool is_new_row = true;
        for (int col = 0; col < code.size;) {
            if (!code.dark(row, col)) {
                ++skipped;
                ++col;
                continue;
            }
            int end = col;
            while (end < code.size && code.dark(row, end)) ++end;
            path += is_new_row ? "M" + std::to_string(col + kMargin) + " " + std::to_string(row + kMargin) + ".5"
                               : "m" + std::to_string(skipped) + " 0";
            path += "h" + std::to_string(end - col);
            skipped = 0;
            is_new_row = false;
            col = end;
        }
    }
    return "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 " + side + " " + side +
           "\" shape-rendering=\"crispEdges\"><path fill=\"#ffffff\" d=\"M0 0h" + side + "v" + side +
           "H0z\"/><path stroke=\"#000000\" d=\"" + path + "\"/></svg>\n";
}

} // namespace ostiarius::qr
