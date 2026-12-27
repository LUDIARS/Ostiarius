// Domain: face-verification
#pragma once
// server/face/staff-session.ts の移植。職員の passkey 確認で渡す、kiosk の特権操作用の短命な権限。実行権を持って呼ぶ。

#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>

#include "http_security/nonce.hpp"

namespace ostiarius::face {

class StaffSessionStore {
public:
    explicit StaffSessionStore(http_security::Clock now = http_security::system_now_ms) : now_(std::move(now)) {}

    std::string create(const std::string& user_id);
    /** 期限内なら職員の user id。 */
    std::optional<std::string> get(const std::optional<std::string>& token);

private:
    struct Session {
        std::string user_id;
        std::int64_t expires_at = 0;
    };
    http_security::Clock now_;
    std::unordered_map<std::string, Session> sessions_;
};

} // namespace ostiarius::face
