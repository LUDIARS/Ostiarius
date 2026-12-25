// Domain: face-verification
#pragma once
// server/face/student-auth-code.ts の移植。生徒本人の authCode を Cernere に交換させる 1 か所。
// accessToken は同意記録 (本人 token 必須) にだけ使い、共有端末へ保存しない。

#include <optional>
#include <string>

#include "cernere/service_token.hpp"
#include "lapilli/json.hpp"

namespace ostiarius::cernere {

struct ResolvedStudent {
    std::string user_id;
    /** 同意記録用の短命 token。Cernere を使わない設定では nullopt。 */
    std::optional<std::string> access_token;
};

class StudentAuth {
public:
    /** uses_cernere が false なら `local:<userId>` をそのまま生徒 ID として受ける (検証・オフライン運用)。 */
    StudentAuth(std::string base_url, ServiceTokenProvider service_token, bool uses_cernere, server::Fetch fetch)
        : base_url_(std::move(base_url)), service_token_(std::move(service_token)), uses_cernere_(uses_cernere), fetch_(std::move(fetch)) {}

    /** code は要求本文の値 (文字列でなければ nullopt)。確かめられなければ nullopt。 */
    std::optional<ResolvedStudent> resolve(const std::optional<std::string>& code) const;

private:
    std::optional<ResolvedStudent> exchange(const std::string& code) const;

    std::string base_url_;
    ServiceTokenProvider service_token_;
    bool uses_cernere_;
    server::Fetch fetch_;
};

} // namespace ostiarius::cernere
