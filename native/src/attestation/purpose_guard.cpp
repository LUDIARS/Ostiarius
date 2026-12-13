#include "attestation/purpose_guard.hpp"

#include "lapilli/crypto.hpp"
#include "lapilli/json.hpp"

namespace ostiarius::attestation {

namespace {

constexpr std::size_t kMaxAttestationBytes = 64 * 1024;

// TS: attestation.split('.') の 1・2 要素目。どちらかが空なら読めない。
std::optional<std::string> read_purpose(std::string_view attestation) {
    if (attestation.size() > kMaxAttestationBytes) return std::nullopt;
    const auto dot = attestation.find('.');
    if (dot == std::string_view::npos || dot == 0) return std::nullopt;
    const auto rest = attestation.substr(dot + 1);
    if (rest.empty() || rest.front() == '.') return std::nullopt;
    const auto body = lapilli::crypto::base64url_decode(attestation.substr(0, dot));
    if (!body) return std::nullopt;
    const auto payload = lapilli::json::try_parse(*body);
    // JSON.parse の結果が null / 真偽値 / 数値 / 文字列なら読めない。配列は purpose が無い扱い。
    if (!payload || !(payload->is_object() || payload->is_array())) return std::nullopt;
    if (payload->is_array()) return attestation_purpose(std::nullopt);
    const auto it = payload->find("purpose");
    if (it == payload->end()) return attestation_purpose(std::nullopt);
    if (!it->is_string()) return std::nullopt;
    return attestation_purpose(it->get<std::string>());
}

} // namespace

std::string attestation_purpose(const std::optional<std::string>& purpose) { return purpose ? *purpose : "attendance"; }

std::optional<std::string> foreign_attestation_purpose(std::string_view attestation, std::string_view expected) {
    auto purpose = read_purpose(attestation);
    if (purpose && *purpose != expected) return purpose;
    return std::nullopt;
}

} // namespace ostiarius::attestation
