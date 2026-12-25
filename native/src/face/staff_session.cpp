// Domain: face-verification
#include "face/staff_session.hpp"

#include "lapilli/crypto.hpp"

namespace ostiarius::face {

namespace {
constexpr std::int64_t kTtlMs = 10 * 60'000;
}

std::string StaffSessionStore::create(const std::string& user_id) {
    const std::int64_t now = now_();
    std::erase_if(sessions_, [now](const auto& entry) { return entry.second.expires_at <= now; });
    auto token = lapilli::crypto::base64url_encode(lapilli::crypto::random_bytes(32));
    sessions_.insert_or_assign(token, Session{user_id, now + kTtlMs});
    return token;
}

std::optional<std::string> StaffSessionStore::get(const std::optional<std::string>& token) {
    if (!token || token->empty()) return std::nullopt;
    const auto it = sessions_.find(*token);
    if (it == sessions_.end()) return std::nullopt;
    if (it->second.expires_at > now_()) return it->second.user_id;
    sessions_.erase(it);
    return std::nullopt;
}

} // namespace ostiarius::face
