// Domain: cocoiru-scoped-session
#include "cocoiru/session_store.hpp"

#include <algorithm>

#include "lapilli/crypto.hpp"
#include "lapilli/text.hpp"
#include "portus/url.hpp"

namespace ostiarius::cocoiru {

namespace {

constexpr std::size_t kMaxPending = 32;
constexpr std::int64_t kMaxLifetimeMs = 900'000;

bool is_alphanumeric(char c) noexcept { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'); }

bool consists_of(std::string_view text, std::string_view symbols) noexcept {
    return std::all_of(text.begin(), text.end(), [&](char c) { return is_alphanumeric(c) || symbols.find(c) != std::string_view::npos; });
}

bool is_project_key(std::string_view text) noexcept {
    if (text.empty() || text.size() > 100 || text.front() == '-' || text.front() == '_') return false;
    return consists_of(text, "_-") && std::none_of(text.begin(), text.end(), [](char c) { return c >= 'A' && c <= 'Z'; });
}

std::string required(const config::Env& env, const char* name) {
    auto value = lapilli::text::js_trim(env(name).value_or(""));
    if (value.empty()) throw std::runtime_error(std::string(name) + " is required for Cocoiru native sessions");
    return value;
}

/** 数え上げ中の交換。例外で抜けても戻す。 */
class Pending {
public:
    explicit Pending(std::size_t& count) : count_(count) { ++count_; }
    ~Pending() { --count_; }
    Pending(const Pending&) = delete;
    Pending& operator=(const Pending&) = delete;

private:
    std::size_t& count_;
};

void require_connected(const IsAborted& is_aborted) {
    if (is_aborted()) throw SessionError(408, "native_request_ended");
}

} // namespace

bool is_opaque(std::string_view text) noexcept { return text.size() == 43 && consists_of(text, "_-"); }

bool is_code_verifier(std::string_view text) noexcept { return text.size() >= 43 && text.size() <= 128 && consists_of(text, "._~-"); }

std::optional<NativeConfig> native_config(const config::Env& env, bool is_tls) {
    NativeConfig out;
    out.interface_name = lapilli::text::js_trim(env("OSTIARIUS_COCOIRU_LAN_INTERFACE").value_or(""));
    if (out.interface_name.empty()) return std::nullopt;
    if (!is_tls) throw std::runtime_error("Cocoiru attendance requires venue TLS");
    out.public_origin = required(env, "OSTIARIUS_PWA_ORIGIN");
    portus::Url url;
    if (!portus::parse_url(out.public_origin, url) || url.scheme != "https" || url.origin() != out.public_origin || !url.userinfo.empty()) {
        throw std::runtime_error("Canonical HTTPS Os public origin required");
    }
    out.project_key = required(env, "CERNERE_PROJECT_KEY");
    out.client_id = required(env, "CERNERE_PROJECT_CLIENT_ID");
    if (!is_project_key(out.project_key) || out.client_id.size() > 200 || !consists_of(out.client_id, "._~-")) {
        throw std::runtime_error("Invalid registered native project identity");
    }
    out.client_secret = required(env, "CERNERE_PROJECT_CLIENT_SECRET");
    return out;
}

NativeSession SessionStore::create(const std::string& code, const std::string& verifier, const IsAborted& is_aborted,
                                   const std::optional<std::string>& previous) {
    require_connected(is_aborted);
    if (!is_opaque(code) || !is_code_verifier(verifier)) throw SessionError(401, "invalid_native_exchange");
    sweep();
    if (entries_.size() + pending_ >= capacity_ || pending_ >= kMaxPending) throw SessionError(503, "native_session_capacity");
    const Pending pending(pending_);
    if (previous) revoke(*previous);
    require_connected(is_aborted);
    return publish(code, verifier, is_aborted);
}

NativeSession SessionStore::publish(const std::string& code, const std::string& verifier, const IsAborted& is_aborted) {
    const auto exchanged = authority_.exchange(code, verifier);
    require_connected(is_aborted);
    const std::string token = lapilli::crypto::base64url_encode(lapilli::crypto::random_bytes(32));
    const std::string key = cernere::sha256_base64url(token);
    const auto grant = authority_.bind(exchanged.project_token, token);
    try {
        require_connected(is_aborted);
        require_valid_grant(grant, exchanged.user, key);
    } catch (const SessionError&) {
        // 結び付けた後で使えないと分かったので、Cernere 側も片付ける。
        try {
            authority_.revoke(grant);
        } catch (const std::runtime_error&) {
            throw SessionError(503, "native_exchange_revocation_unconfirmed");
        }
        throw;
    }
    entries_.emplace(key, std::make_shared<Entry>(Entry{grant, grant.expires_at_ms}));
    return {token, grant.expires_at};
}

void SessionStore::require_valid_grant(const cernere::BoundSession& grant, const cernere::CompositeUser& user, const std::string& key) const {
    const std::int64_t now = now_();
    if (grant.project_key != project_key_ || grant.user != user || grant.session_binding != key || grant.expires_at_ms <= now ||
        grant.expires_at_ms > now + kMaxLifetimeMs || entries_.contains(key)) {
        throw SessionError(401, "invalid_native_session_binding");
    }
}

std::string SessionStore::run(const std::string& token, const cernere::ServiceOperation& operation, const IsAborted& is_aborted,
                              const std::function<bool()>& authorize,
                              const std::function<std::string(const std::string&, const std::function<bool()>&)>& execute) {
    if (!is_opaque(token)) throw SessionError(401, "native_session_required");
    const std::string key = cernere::sha256_base64url(token);
    const auto entry = find(key, is_aborted);
    try {
        const auto checked = authority_.check(entry->grant);
        require_current(key, entry, is_aborted);
        if (checked.project_key != project_key_ || checked.expires_at_ms > entry->expires_at || checked.expires_at_ms <= now_()) {
            entries_.erase(key);
            throw SessionError(401, "native_session_changed");
        }
        entry->grant = checked;
        entry->expires_at = checked.expires_at_ms;
        const auto is_current = [&] {
            const auto it = entries_.find(key);
            return !is_aborted() && it != entries_.end() && it->second == entry && entry->expires_at > now_();
        };
        return authority_.run(
            checked, operation,
            [&] {
                require_current(key, entry, is_aborted);
                return authorize() && is_current();
            },
            [&] {
                require_current(key, entry, is_aborted);
                if (!authorize()) throw SessionError(401, "native_resource_owner_ended");
                return execute(checked.user.id, is_current);
            });
    } catch (const cernere::AuthorityError& error) {
        if (error.status == 401 || error.status == 403) entries_.erase(key);
        throw;
    }
}

void SessionStore::revoke(const std::string& token) {
    if (!is_opaque(token)) throw SessionError(401, "native_session_required");
    const auto found = entries_.extract(cernere::sha256_base64url(token));
    if (!found.empty() && found.mapped()->expires_at > now_()) authority_.revoke(found.mapped()->grant);
}

SessionStore::EntryPtr SessionStore::find(const std::string& key, const IsAborted& is_aborted) const {
    const auto it = entries_.find(key);
    if (it == entries_.end()) throw SessionError(401, "native_session_required");
    require_current(key, it->second, is_aborted);
    return it->second;
}

void SessionStore::require_current(const std::string& key, const EntryPtr& entry, const IsAborted& is_aborted) const {
    require_connected(is_aborted);
    const auto it = entries_.find(key);
    if (it == entries_.end() || it->second != entry || entry->expires_at <= now_()) throw SessionError(401, "native_session_ended");
}

void SessionStore::sweep() {
    const std::int64_t now = now_();
    std::erase_if(entries_, [now](const auto& entry) { return entry.second->expires_at <= now; });
}

} // namespace ostiarius::cocoiru
