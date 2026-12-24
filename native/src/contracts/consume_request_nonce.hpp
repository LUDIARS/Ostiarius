// Domain: lan-http-security
#pragma once
// C-19 consume_request_nonce: 無ければ missing、出された nonce は以後使えない。
#include "contracts/contract_runtime.hpp"
#include "http_security/nonce.hpp"

namespace ostiarius::contracts {
inline const auto consume_request_nonce_checks = augur::post_only([](const auto& result, auto& store, const auto& nonce) -> augur::Verdict {
    using http_security::RequestNonceOutcome;
    if (!nonce || nonce->empty()) {
        return result == RequestNonceOutcome::missing ? augur::pass() : augur::fail("an absent nonce must be reported as missing");
    }
    if (result == RequestNonceOutcome::missing) return augur::fail("a supplied nonce must not be reported as missing");
    return !store.is_outstanding(std::string(*nonce)) ? augur::pass() : augur::fail("a nonce must not stay usable after it is presented");
});
}
