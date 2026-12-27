// Domain: credential-cache
#include "kiosk/identity_sessions.hpp"

#include "portus/id.hpp"

namespace ostiarius::kiosk {

std::string_view to_string(IdentityState state) noexcept {
    switch (state) {
    case IdentityState::idle: return "idle";
    case IdentityState::scanning: return "scanning";
    case IdentityState::challenging: return "challenging";
    case IdentityState::issued: return "issued";
    case IdentityState::fallback: return "fallback";
    }
    return "idle";
}

IdentitySessionStore::Created IdentitySessionStore::create() {
    const std::int64_t now = now_();
    std::erase_if(sessions_, [now](const auto& entry) { return entry.second.expires_at <= now; });
    Created out{portus::uuidv4(), now + ttl_ms_};
    sessions_.insert_or_assign(out.session_id, IdentitySession{out.expires_at, IdentityState::idle, std::nullopt});
    return out;
}

IdentitySession* IdentitySessionStore::find(const std::string& session_id) {
    const auto it = sessions_.find(session_id);
    if (it == sessions_.end()) return nullptr;
    if (it->second.expires_at > now_()) return &it->second;
    sessions_.erase(it);
    return nullptr;
}

const IdentitySession* IdentitySessionStore::get(const std::string& session_id) { return find(session_id); }

bool IdentitySessionStore::touch(const std::string& session_id) {
    auto* session = find(session_id);
    if (!session) return false;
    session->expires_at = now_() + ttl_ms_;
    return true;
}

bool IdentitySessionStore::transition(const std::string& session_id, IdentityState state, std::optional<std::string> method) {
    auto* session = find(session_id);
    if (!session) return false;
    session->state = state;
    if (method) session->method = std::move(method);
    session->expires_at = now_() + ttl_ms_;
    return true;
}

} // namespace ostiarius::kiosk
