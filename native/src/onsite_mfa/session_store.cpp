// Domain: onsite-mfa
#include "onsite_mfa/session_store.hpp"

#include <algorithm>

#include "portus/id.hpp"
#include "contracts/contract_runtime.hpp" /* augur-inject:import:d95f5fcd */
#include "../contracts/open_onsite_mfa_session.hpp" /* augur-inject:contract-predicate:4cb4790e */

namespace ostiarius::onsite_mfa {

lapilli::Json View::to_json() const {
    lapilli::Json out{{"state", state}};
    if (error) out["error"] = *error;
    return out;
}

const Session* SessionStore::active() {
    sweep();
    for (const auto& [id, session] : sessions_) {
        if (session.state == State::submitting) return &session;
        if (session.state == State::waiting && session.expires_at > now_()) return &session;
    }
    return nullptr;
}

const Session& SessionStore::create(const std::string& nonce) {
    Session session;
    session.session_id = portus::uuidv4();
    session.nonce = nonce;
    session.expires_at = now_() + ttl_ms_;
    const std::string id = session.session_id;
    return sessions_.insert_or_assign(id, std::move(session)).first->second;
}

bool SessionStore::has_nonce(const std::string& nonce) {
    sweep();
    return std::any_of(sessions_.begin(), sessions_.end(), [&](const auto& entry) { return entry.second.nonce == nonce; });
}

std::optional<View> SessionStore::view(const std::string& session_id) {
    sweep();
    const auto it = sessions_.find(session_id);
    if (it == sessions_.end()) return std::nullopt;
    const auto& session = it->second;
    switch (session.state) {
    case State::submitting: return View{"waiting", std::nullopt};
    case State::waiting: return View{session.expires_at > now_() ? "waiting" : "expired", std::nullopt};
    case State::submitted: return View{"submitted", std::nullopt};
    case State::rejected: break;
    }
    return View{"rejected", session.error};
}

std::optional<std::string> SessionStore::claim(const std::string& session_id) {
    const auto it = sessions_.find(session_id);
    if (it == sessions_.end() || it->second.state != State::waiting || it->second.expires_at <= now_()) return std::nullopt;
    it->second.state = State::submitting;
    return it->second.nonce;
}

void SessionStore::settle(const std::string& session_id, std::optional<std::string> error) {
    const auto it = sessions_.find(session_id);
    if (it == sessions_.end() || it->second.state != State::submitting) return;
    it->second.state = error ? State::rejected : State::submitted;
    it->second.error = error.value_or("");
}

void SessionStore::sweep() {
    const std::int64_t now = now_();
    // 期限の後も同じ長さだけ残し、状態の参照と nonce の再送の検出に使う。
    std::erase_if(sessions_, [&](const auto& entry) {
        return entry.second.state != State::submitting && entry.second.expires_at + ttl_ms_ <= now;
    });
}

std::string_view to_string(OpenRefusal refusal) noexcept {
    return refusal == OpenRefusal::kiosk_busy ? "kiosk_busy" : "nonce_reused";
}

OpenResult open_onsite_mfa_session(SessionStore& store, const std::string& nonce) { return ::augur::invoke_observed(::augur::ContractSpec{"C-12", "b75e0a5b", "src/onsite_mfa/session_store.cpp:79"}, ostiarius::contracts::open_onsite_mfa_session_checks, [&]() -> OpenResult { /* augur-inject:contract-wrap:b75e0a5b */
    if (store.has_nonce(nonce)) return OpenRefusal::nonce_reused;
    if (store.active() != nullptr) return OpenRefusal::kiosk_busy;
    const auto& session = store.create(nonce);
    return Opened{session.session_id, session.expires_at};
}, store, nonce); /* augur-inject:contract-end:b75e0a5b */ }

} // namespace ostiarius::onsite_mfa
