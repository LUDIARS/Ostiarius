// Domain: attestation-signing
#pragma once
// server/attestation.ts の attestationPurpose と server/attestation-purpose-guard.ts の移植。
// 送信経路ごとの purpose の取り違えを、送る前に検出する
// (出席へは attendance、現地確認 MFA へは mfa、会場登録へは registration だけ)。

#include <optional>
#include <string>
#include <string_view>

namespace ostiarius::attestation {

/** purpose の読み取り。欠落した旧形式は出席用 (attendance) とみなす。 */
std::string attestation_purpose(const std::optional<std::string>& purpose);

/** 読み取れる purpose が expected と違えばその purpose、同じか読めなければ nullopt。 */
std::optional<std::string> foreign_attestation_purpose(std::string_view attestation, std::string_view expected);

} // namespace ostiarius::attestation
