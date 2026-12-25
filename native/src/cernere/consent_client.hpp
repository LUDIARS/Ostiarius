// Domain: face-verification
#pragma once
// server/face/cernere-consent-client.ts の移植。Cernere の同意記録の記録と撤回だけを担う (生体情報は運ばない)。
// 記録は生徒本人の token でしかできず、撤回は service token で行う。

#include <cstdint>
#include <optional>
#include <string>

#include "cernere/service_token.hpp"

namespace ostiarius::cernere {

/** Cernere が配る、いまの同意の版と文面。 */
struct ConsentPolicy {
    std::string version;
    std::string text;
};

struct RecordedConsent {
    std::string consent_id;
    /** 生徒に示した版。 */
    std::string policy_version;
    std::int64_t at = 0;
};

struct ConsentAnswer {
    /** 記録できなければ nullopt。 */
    std::optional<RecordedConsent> recorded;
    /** 示した版がもう今の版ではない (409)。新しい文面を示し直す。 */
    bool is_policy_outdated = false;
};

struct RevokeConsentInput {
    std::string user_id;
    /** 立ち会った職員。 */
    std::string revoked_by;
};

class ConsentClient {
public:
    ConsentClient(std::string base_url, ServiceTokenProvider service_token, std::string facility_id, server::Fetch fetch,
                  http_security::Clock now = http_security::system_now_ms)
        : base_url_(std::move(base_url)), service_token_(std::move(service_token)), facility_id_(std::move(facility_id)),
          fetch_(std::move(fetch)), now_(std::move(now)) {}

    /** 生徒に示す版と文面。取れなければ nullopt (同意を求めずに登録を始めない)。 */
    std::optional<ConsentPolicy> fetch_policy() const;
    /** 生徒に示した版そのものを記録する。 */
    ConsentAnswer record_consent(const std::string& student_access_token, const std::string& policy_version) const;
    /** 届かなければ false (呼び出し側が outbox で持ち越す)。 */
    bool revoke_consent(const RevokeConsentInput& input) const;

private:
    std::string base_url_;
    ServiceTokenProvider service_token_;
    std::string facility_id_;
    server::Fetch fetch_;
    http_security::Clock now_;
};

} // namespace ostiarius::cernere
