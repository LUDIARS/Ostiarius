// Domain: native-runtime
#include "server/request_target.hpp"

#include <algorithm>
#include <vector>

#include "lapilli/text.hpp"
#include "portus/http.hpp"

namespace ostiarius::server {

namespace {

int hex_value(char c) noexcept {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

bool is_escape(std::string_view text, std::size_t at) noexcept {
    return at + 2 < text.size() && text[at] == '%' && hex_value(text[at + 1]) >= 0 && hex_value(text[at + 2]) >= 0;
}

/** decodeURI が復号せずに残す文字。`%25` は Hono が残す。 */
constexpr std::string_view kUriReserved = ";/?:@&=+$,#%";

/** %XX の連なりを復号する。UTF-8 として読めなければ nullopt。 */
std::optional<std::string> decode_run(std::string_view run, std::string_view keep) {
    std::string bytes;
    for (std::size_t i = 0; i < run.size(); i += 3) {
        bytes.push_back(static_cast<char>(hex_value(run[i + 1]) * 16 + hex_value(run[i + 2])));
    }
    if (!lapilli::text::is_valid_utf8(bytes)) return std::nullopt;
    std::string out;
    for (std::size_t i = 0; i < bytes.size(); ++i) {
        if (keep.find(bytes[i]) != std::string_view::npos) out.append(run.substr(i * 3, 3));
        else out.push_back(bytes[i]);
    }
    return out;
}

/** decodeURI / decodeURIComponent。読めない %XX の連なりはそのまま残す (Hono の tryDecode)。 */
std::string try_decode(std::string_view text, std::string_view keep) {
    std::string out;
    for (std::size_t i = 0; i < text.size();) {
        if (!is_escape(text, i)) {
            out.push_back(text[i++]);
            continue;
        }
        std::size_t end = i;
        while (is_escape(text, end)) end += 3;
        const auto run = text.substr(i, end - i);
        const auto decoded = decode_run(run, keep);
        if (decoded) out += *decoded;
        else out += run;
        i = end;
    }
    return out;
}

/** WHATWG URL の path percent-encode set に入る ASCII。 */
bool needs_path_escape(unsigned char c) noexcept {
    return c <= 0x20 || c == 0x7f || c == '"' || c == '<' || c == '>' || c == '^' || c == '`' || c == '{' || c == '}';
}

std::string escape_path_segment(std::string_view segment) {
    constexpr std::string_view kHex = "0123456789ABCDEF";
    std::string out;
    for (const char ch : segment) {
        const auto c = static_cast<unsigned char>(ch);
        if (!needs_path_escape(c)) {
            out.push_back(ch);
            continue;
        }
        out.push_back('%');
        out.push_back(kHex[c >> 4]);
        out.push_back(kHex[c & 15]);
    }
    return out;
}

enum class Dots { none, single, twice };

/** `.` / `..` と、その `%2e` 表記。 */
Dots dot_segment(std::string_view segment) {
    std::string plain;
    for (std::size_t i = 0; i < segment.size(); ++i) {
        if (is_escape(segment, i) && segment[i + 1] == '2' && (segment[i + 2] == 'e' || segment[i + 2] == 'E')) {
            plain.push_back('.');
            i += 2;
        } else {
            plain.push_back(segment[i]);
        }
    }
    if (plain == ".") return Dots::single;
    if (plain == "..") return Dots::twice;
    return Dots::none;
}

std::string normalize_path(std::string_view path) {
    std::vector<std::string> segments;
    const auto parts = lapilli::text::split(path.substr(1), '/');
    for (std::size_t i = 0; i < parts.size(); ++i) {
        const bool is_last = i + 1 == parts.size();
        const auto dots = dot_segment(parts[i]);
        if (dots == Dots::none) {
            segments.push_back(escape_path_segment(parts[i]));
            continue;
        }
        if (dots == Dots::twice && !segments.empty()) segments.pop_back();
        if (is_last) segments.emplace_back();
    }
    std::string out;
    for (const auto& segment : segments) out += "/" + segment;
    return out.empty() ? "/" : out;
}

} // namespace

std::optional<RequestTarget> parse_request_target(std::string_view target) {
    if (target.empty() || target.front() != '/') return std::nullopt;
    // 非 ASCII と制御文字は Node の HTTP パーサが 400 にする。
    if (std::any_of(target.begin(), target.end(), [](char c) { return static_cast<unsigned char>(c) <= 0x20 || static_cast<unsigned char>(c) >= 0x7f; })) {
        return std::nullopt;
    }
    target = target.substr(0, target.find('#'));
    const auto question = target.find('?');
    const auto path = target.substr(0, question);
    if (path.find('\\') != std::string_view::npos) return std::nullopt;
    RequestTarget out;
    out.path = try_decode(normalize_path(path), kUriReserved);
    if (question != std::string_view::npos) out.query = std::string(target.substr(question + 1));
    return out;
}

std::string decode_component(std::string_view text) { return try_decode(text, {}); }

std::optional<std::string> query_value(std::string_view query, std::string_view key) {
    return portus::first_query_value("/?" + std::string(query), key);
}

} // namespace ostiarius::server
