// Domain: onsite-mfa
#pragma once
// server/onsite-mfa/session-store.ts の移植。利用者端末が施設 LAN から届けた nonce を 1 件だけ持ち、kiosk の「確認待ち」に使う。
// 同じ nonce は保持期間 (期限の後も含めて 10 分) に 1 回だけ。実行権を持って呼ぶ。

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <variant>

#include "http_security/nonce.hpp"
#include "lapilli/json.hpp"

namespace ostiarius::onsite_mfa {

inline constexpr std::int64_t kSessionTtlMs = 5 * 60'000;

/** submitting は Cernere へ送信中 (端末には waiting と見せる)。 */
enum class State { waiting, submitting, submitted, rejected };

struct Session {
    std::string session_id;
    std::string nonce;
    std::int64_t expires_at = 0;
    State state = State::waiting;
    /** rejected のときだけ。 */
    std::string error;
};

/** 端末と kiosk に見せる状態: waiting | submitted | rejected | expired。 */
struct View {
    std::string state;
    std::optional<std::string> error;

    lapilli::Json to_json() const;
};

class SessionStore {
public:
    explicit SessionStore(std::int64_t ttl_ms = kSessionTtlMs, http_security::Clock now = http_security::system_now_ms)
        : ttl_ms_(ttl_ms), now_(std::move(now)) {}

    std::int64_t now() const { return now_(); }
    /** 期限内の確認待ち (送信中を含む)。無ければ nullptr。次の変更まで有効。 */
    const Session* active();
    /** 排他の判定は open_session がする。 */
    const Session& create(const std::string& nonce);
    bool has_nonce(const std::string& nonce);
    std::optional<View> view(const std::string& session_id);
    /** 期限内の確認待ちを送信中にする。二重に送らないよう 1 回だけ nonce を返す。 */
    std::optional<std::string> claim(const std::string& session_id);
    /** 送信の結果を記録する (error が無ければ受理)。送信中でなければ何もしない。 */
    void settle(const std::string& session_id, std::optional<std::string> error);

private:
    void sweep();

    std::int64_t ttl_ms_;
    http_security::Clock now_;
    std::map<std::string, Session> sessions_;
};

struct Opened {
    std::string session_id;
    std::int64_t expires_at = 0;
};
enum class OpenRefusal { kiosk_busy, nonce_reused };
std::string_view to_string(OpenRefusal refusal) noexcept;
using OpenResult = std::variant<Opened, OpenRefusal>;

/** 確認待ちを 1 件だけ開く。 */
OpenResult open_onsite_mfa_session(SessionStore& store, const std::string& nonce);

} // namespace ostiarius::onsite_mfa
