// Domain: onsite-mfa
#pragma once
// C-12 open_onsite_mfa_session(store, nonce): 同時に有効な確認待ちは 1 件、期限は 5 分以内。断る理由は使用中か nonce の再送だけ。
#include <variant>

#include "contracts/contract_runtime.hpp"
#include "onsite_mfa/session_store.hpp"

namespace ostiarius::contracts {
inline const auto open_onsite_mfa_session_checks = augur::post_only([](const auto& result, auto& store, const auto& nonce) -> augur::Verdict {
    if (const auto* refusal = std::get_if<onsite_mfa::OpenRefusal>(&result)) {
        if (*refusal == onsite_mfa::OpenRefusal::nonce_reused) {
            return store.has_nonce(nonce) ? augur::pass() : augur::fail("nonce_reused only for a nonce already seen");
        }
        return store.active() != nullptr ? augur::pass() : augur::fail("kiosk_busy only while another session is active");
    }
    const auto& opened = std::get<onsite_mfa::Opened>(result);
    const auto* active = store.active();
    if (active == nullptr || active->session_id != opened.session_id) return augur::fail("the opened session must be the only active one");
    const auto ttl = opened.expires_at - store.now();
    return ttl > 0 && ttl <= onsite_mfa::kSessionTtlMs ? augur::pass() : augur::fail("a session must expire within 5 minutes");
});
}
