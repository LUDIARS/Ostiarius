// Domain: lan-http-security
#include "http_security/nonce.hpp"

#include <chrono>

#include "lapilli/crypto.hpp"
#include "contracts/contract_runtime.hpp" /* augur-inject:import:28ebcfb2 */
#include "../contracts/consume_request_nonce.hpp" /* augur-inject:contract-predicate:ec169b82 */

namespace ostiarius::http_security {

std::int64_t system_now_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

ChallengeStore::ChallengeStore(std::int64_t ttl_ms, Clock now) : ttl_ms_(ttl_ms), now_(std::move(now)) {}

std::int64_t ChallengeStore::put(const std::string& challenge) {
    const std::int64_t expires_at = now_() + ttl_ms_;
    std::lock_guard lock(mutex_);
    expires_at_.insert_or_assign(challenge, expires_at);
    return expires_at;
}

bool ChallengeStore::consume(const std::string& challenge) {
    std::int64_t expires_at = 0;
    {
        std::lock_guard lock(mutex_);
        const auto it = expires_at_.find(challenge);
        if (it == expires_at_.end()) return false;
        expires_at = it->second;
        expires_at_.erase(it);
    }
    return expires_at >= now_();
}

void ChallengeStore::sweep() {
    const std::int64_t now = now_();
    std::lock_guard lock(mutex_);
    for (auto it = expires_at_.begin(); it != expires_at_.end();) {
        if (it->second < now) {
            it = expires_at_.erase(it);
        } else {
            ++it;
        }
    }
}

RequestNonceStore::RequestNonceStore(std::int64_t ttl_ms, Clock now) : store_(ttl_ms, now), now_(std::move(now)) {}

IssuedNonce RequestNonceStore::issue() {
    store_.sweep();
    std::string nonce = lapilli::crypto::base64url_encode(lapilli::crypto::random_bytes(32));
    const std::int64_t expires_at = store_.put(nonce);
    const std::int64_t now = now_();
    std::lock_guard lock(mutex_);
    for (auto it = outstanding_.begin(); it != outstanding_.end();) {
        if (it->second < now) {
            it = outstanding_.erase(it);
        } else {
            ++it;
        }
    }
    outstanding_.insert_or_assign(nonce, expires_at);
    return {std::move(nonce), expires_at};
}

bool RequestNonceStore::consume(const std::string& nonce) {
    {
        std::lock_guard lock(mutex_);
        outstanding_.erase(nonce);
    }
    return store_.consume(nonce);
}

bool RequestNonceStore::is_outstanding(const std::string& nonce) {
    std::lock_guard lock(mutex_);
    const auto it = outstanding_.find(nonce);
    return it != outstanding_.end() && it->second >= now_();
}

RequestNonceOutcome consume_request_nonce(RequestNonceStore& store, std::optional<std::string_view> nonce) { return ::augur::invoke_observed(::augur::ContractSpec{"C-19", "397b10d7", "src/http_security/nonce.cpp:80"}, ostiarius::contracts::consume_request_nonce_checks, [&]() -> RequestNonceOutcome { /* augur-inject:contract-wrap:397b10d7 */
    if (!nonce || nonce->empty()) return RequestNonceOutcome::missing;
    return store.consume(std::string(*nonce)) ? RequestNonceOutcome::accepted : RequestNonceOutcome::rejected;
}, store, nonce); /* augur-inject:contract-end:397b10d7 */ }

std::string_view to_string(RequestNonceOutcome value) noexcept {
    switch (value) {
    case RequestNonceOutcome::accepted: return "accepted";
    case RequestNonceOutcome::missing: return "missing";
    case RequestNonceOutcome::rejected: return "rejected";
    }
    return "rejected";
}

} // namespace ostiarius::http_security
