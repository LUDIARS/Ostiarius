// Domain: facility-location
#include "config/facility_location.hpp"

#include <charconv>
#include <cmath>
#include <iostream>
#include <string>

#include "lapilli/text.hpp"
#include "contracts/contract_runtime.hpp" /* augur-inject:import:1e476acf */
#include "../contracts/resolve_facility_location.hpp" /* augur-inject:contract-predicate:e854e596 */

namespace ostiarius::config {

namespace {

constexpr const char* kLatKey = "OSTIARIUS_FACILITY_LAT";
constexpr const char* kLonKey = "OSTIARIUS_FACILITY_LON";
constexpr const char* kRadiusKey = "OSTIARIUS_FACILITY_RADIUS_M";
constexpr std::int64_t kMaxSafeInteger = 9007199254740991; // Number.MAX_SAFE_INTEGER

bool is_digit(char c) { return c >= '0' && c <= '9'; }

// TS: /^[+-]?(\d+(\.\d*)?|\.\d+)$/ を通ったものを Number() し、有限なら返す。
std::optional<double> parse_decimal(const std::string& raw) {
    std::size_t i = 0;
    bool negative = false;
    if (i < raw.size() && (raw[i] == '+' || raw[i] == '-')) negative = raw[i++] == '-';
    const std::size_t int_start = i;
    while (i < raw.size() && is_digit(raw[i])) ++i;
    const std::size_t int_digits = i - int_start;
    std::size_t frac_digits = 0;
    bool dot = false;
    if (i < raw.size() && raw[i] == '.') {
        dot = true;
        ++i;
        const std::size_t frac_start = i;
        while (i < raw.size() && is_digit(raw[i])) ++i;
        frac_digits = i - frac_start;
    }
    if (i != raw.size()) return std::nullopt;
    if (int_digits == 0 && (!dot || frac_digits == 0)) return std::nullopt;

    // from_chars は先頭の '+' を受け付けないので符号は外して読む。"1." は "1" として読む。
    std::string digits = raw.substr(int_start);
    if (!digits.empty() && digits.back() == '.') digits.pop_back();
    double value = 0;
    const auto result = std::from_chars(digits.data(), digits.data() + digits.size(), value);
    if (result.ec == std::errc::result_out_of_range) {
        // 指数が無いので、溢れるのは整数部が巨大なとき (Infinity → 不正)。それ以外は 0 への下位桁あふれ。
        bool nonzero_int = false;
        for (std::size_t k = int_start; k < int_start + int_digits; ++k) nonzero_int = nonzero_int || raw[k] != '0';
        if (nonzero_int) return std::nullopt;
        value = 0;
    } else if (result.ec != std::errc() || result.ptr != digits.data() + digits.size()) {
        return std::nullopt;
    }
    if (!std::isfinite(value)) return std::nullopt;
    return negative ? -value : value;
}

// TS: /^\d+$/ を通ったものを Number() し、安全な整数で 0 より大きければ返す。
std::optional<std::int64_t> parse_radius(const std::string& raw) {
    if (raw.empty()) return std::nullopt;
    for (const char c : raw)
        if (!is_digit(c)) return std::nullopt;
    std::size_t start = 0;
    while (start + 1 < raw.size() && raw[start] == '0') ++start;
    if (raw.size() - start > 16) return std::nullopt; // 2^53 を超える桁数
    std::int64_t n = 0;
    for (std::size_t k = start; k < raw.size(); ++k) n = n * 10 + (raw[k] - '0');
    if (n <= 0 || n > kMaxSafeInteger) return std::nullopt;
    return n;
}

std::optional<FacilityLocation> invalid(const char* key) {
    // 値そのものは出さない (会場の座標をログへ残さない)。
    std::cerr << "[ostiarius] " << key << " が不正なため位置の宣言を出しません (GPS チェックイン不可)\n";
    return std::nullopt;
}

std::string trimmed(const Env& env, const char* key) {
    const auto value = env(key);
    return value ? lapilli::text::js_trim(*value) : std::string();
}

} // namespace

std::optional<FacilityLocation> resolve_facility_location(const Env& env) { return ::augur::invoke_observed(::augur::ContractSpec{"C-23", "1e7ec0d1", "src/config/facility_location.cpp:87"}, ostiarius::contracts::resolve_facility_location_checks, [&]() -> std::optional<FacilityLocation> { /* augur-inject:contract-wrap:1e7ec0d1 */
    const std::string lat_raw = trimmed(env, kLatKey);
    const std::string lon_raw = trimmed(env, kLonKey);
    const std::string radius_raw = trimmed(env, kRadiusKey);
    if (lat_raw.empty() || lon_raw.empty() || radius_raw.empty()) return std::nullopt;

    const auto lat = parse_decimal(lat_raw);
    const auto lon = parse_decimal(lon_raw);
    const auto radius = parse_radius(radius_raw);
    if (!lat || *lat < -90 || *lat > 90) return invalid(kLatKey);
    if (!lon || *lon < -180 || *lon > 180) return invalid(kLonKey);
    if (!radius) return invalid(kRadiusKey);
    return FacilityLocation{*lat, *lon, *radius};
}, env); /* augur-inject:contract-end:1e7ec0d1 */ }

} // namespace ostiarius::config
