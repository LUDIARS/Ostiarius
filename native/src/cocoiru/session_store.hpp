// Domain: cocoiru-scoped-session
#pragma once
// server/cocoiru-session-store.ts・cocoiru-native-config.ts の移植。Cocoiru の画面から使う、このプロセスだけの短命なセッション。
// 認可の正本は Cernere で、操作のたびに確かめる。実行権を持って呼ぶ。

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <unordered_map>

#include "cernere/composite.hpp"
#include "config/env.hpp"
#include "http_security/nonce.hpp"

namespace ostiarius::cocoiru {

struct NativeConfig {
    std::string interface_name;
    std::string public_origin;
    std::string project_key;
    std::string client_id;
    std::string client_secret;
};

/** インタフェースの指定が無ければ nullopt。半端な設定は std::runtime_error (起動しない)。 */
std::optional<NativeConfig> native_config(const config::Env& env, bool is_tls);

/** 利用者へ返す失敗 (状態と固定のコード)。 */
class SessionError : public std::runtime_error {
public:
    SessionError(int status, const std::string& code) : std::runtime_error(code), status(status) {}
    int status;
};

/** 要求した相手が切ったか。 */
using IsAborted = std::function<bool()>;

struct NativeSession {
    std::string token;
    std::string expires_at;
};

class SessionStore {
public:
    SessionStore(cernere::Composite& authority, std::string project_key, http_security::Clock now = http_security::system_now_ms,
                 std::size_t capacity = 10'000)
        : authority_(authority), project_key_(std::move(project_key)), now_(std::move(now)), capacity_(capacity) {}

    /** code を交換してセッションを作る。previous があれば先に失効させる。 */
    NativeSession create(const std::string& code, const std::string& verifier, const IsAborted& is_aborted, const std::optional<std::string>& previous);
    /**
     * Cernere の許可を取ってから execute(user_id, is_current) を動かし、その戻り値を返す。
     * authorize はその直前にもう一度呼ぶ。
     */
    std::string run(const std::string& token, const cernere::ServiceOperation& operation, const IsAborted& is_aborted,
                    const std::function<bool()>& authorize,
                    const std::function<std::string(const std::string& user_id, const std::function<bool()>& is_current)>& execute);
    /** この端末では先に無効にし、続けて Cernere へ失効を伝える。 */
    void revoke(const std::string& token);

private:
    struct Entry {
        cernere::BoundSession grant;
        std::int64_t expires_at = 0;
    };
    using EntryPtr = std::shared_ptr<Entry>;

    NativeSession publish(const std::string& code, const std::string& verifier, const IsAborted& is_aborted);
    void require_valid_grant(const cernere::BoundSession& grant, const cernere::CompositeUser& user, const std::string& key) const;
    EntryPtr find(const std::string& key, const IsAborted& is_aborted) const;
    void require_current(const std::string& key, const EntryPtr& entry, const IsAborted& is_aborted) const;
    void sweep();

    cernere::Composite& authority_;
    std::string project_key_;
    http_security::Clock now_;
    std::size_t capacity_;
    std::size_t pending_ = 0;
    std::unordered_map<std::string, EntryPtr> entries_;
};

/** 32 バイトの base64url (43 文字) の形か。 */
bool is_opaque(std::string_view text) noexcept;
/** PKCE の verifier (43〜128 文字) の形か。 */
bool is_code_verifier(std::string_view text) noexcept;

} // namespace ostiarius::cocoiru
