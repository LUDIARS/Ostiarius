// Domain: venue-registration
#pragma once
// C-24 sign_venue_registration_attestation: sub=null・lan・network・registration の会場登録 attestation。
#include "contracts/contract_runtime.hpp"
#include "contracts/support.hpp"

namespace ostiarius::contracts {
inline const auto sign_venue_registration_attestation_checks =
    augur::post_only([](const std::string& token, const auto&, const auto&) -> augur::Verdict {
        const auto payload = support::compact_payload(token);
        if (!payload) return augur::fail("attestation must be payload.signature");
        if (!support::keys_in_order(*payload, support::kAttestationFieldOrder)) return augur::fail("payload keys must follow the fixed order");
        if (!payload->at("sub").is_null()) return augur::fail("registration must not carry a subject");
        if (support::string_or_empty(*payload, "method") != "lan" || support::string_or_empty(*payload, "assurance") != "network") {
            return augur::fail("registration must be method=lan, assurance=network");
        }
        return support::string_or_empty(*payload, "purpose") == "registration" ? augur::pass() : augur::fail("purpose must be registration");
    });
}
