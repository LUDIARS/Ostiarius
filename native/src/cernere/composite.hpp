// Domain: cocoiru-scoped-session
#pragma once
// server/vendor/cernere-composite のうち、Ostiarius が使う部分の移植 (composite.ts の交換と資格情報、service-session.ts)。
// 利用者のログインをこのサービスの資格情報で交換し、操作のたびに Cernere の許可を取る。許可は使い回さず、再試行もしない。

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>

#include "cernere/shared_token.hpp"
#include "lapilli/json.hpp"
#include "server/fetch.hpp"

namespace ostiarius::cernere {

/** Cernere が拒んだ、または答えられなかった (HTTP の状態つき)。 */
class AuthorityError : public std::runtime_error {
public:
    explicit AuthorityError(int status)
        : std::runtime_error("Cernere service authority denied or unavailable (" + std::to_string(status) + ")"), status(status) {}
    int status;
};

/** 応答が契約の形でない・確認できない。 */
class CompositeError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

struct CompositeConfig {
    std::string cernere_url;
    std::string project_key;
    std::string client_id;
    std::string client_secret;
};

struct CompositeUser {
    std::string id;
    std::string role;
    bool operator==(const CompositeUser&) const = default;
};

struct ExchangeResult {
    std::string project_token;
    CompositeUser user;
};

/** Cernere に結び付けた、このサービスのセッション。 */
struct BoundSession {
    std::string project_token;
    std::string session_binding;
    CompositeUser user;
    std::string project_key;
    /** ISO 8601 (Cernere が返したまま)。 */
    std::string expires_at;
    std::int64_t expires_at_ms = 0;
};

struct ServiceOperation {
    std::string action;
    std::string resource;
    /** 要求の本文そのまま (要約を許可に結び付ける)。 */
    std::string body;
};

/** ISO 8601 の日時 (Date.parse のうち Cernere が使う形)。読めなければ nullopt。 */
std::optional<std::int64_t> parse_iso_time(std::string_view text);

/** 実行権を持って呼ぶ。通信できなければ portus::FetchError。 */
class Composite {
public:
    /** 接続先が https でも loopback の http でもなければ CompositeError (起動しない)。 */
    Composite(CompositeConfig config, server::Fetch fetch, server::Turn& turn, http_security::Clock now = http_security::system_now_ms);

    /** 画面が受け取った一回限りの code を交換する。 */
    ExchangeResult exchange(const std::string& code, const std::string& verifier);
    BoundSession bind(const std::string& project_token, const std::string& opaque_session_id);
    BoundSession check(const BoundSession& session);
    void revoke(const BoundSession& session);
    /** important な操作の許可を取って消費し、authorize が真なら execute を続けて動かす (間に通信を挟まない)。 */
    std::string run(const BoundSession& session, const ServiceOperation& operation, const std::function<bool()>& authorize,
                    const std::function<std::string()>& execute);

private:
    TimedToken authenticate_project() const;
    lapilli::Json authority(const std::string& action, const lapilli::Json& body);
    lapilli::Json post(const std::string& path, const lapilli::Json& body, int timeout_ms);
    lapilli::Json live_credentials(const BoundSession& session) const;
    BoundSession read_metadata(const lapilli::Json& value) const;

    CompositeConfig config_;
    std::string origin_;
    server::Fetch fetch_;
    http_security::Clock now_;
    SharedToken project_credential_;
};

/** createHash('sha256').update(text).digest('base64url') */
std::string sha256_base64url(std::string_view text);

} // namespace ostiarius::cernere
