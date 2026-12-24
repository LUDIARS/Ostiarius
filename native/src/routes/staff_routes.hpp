// Domain: face-verification
#pragma once
// server/routes/identity-staff.ts の移植。職員の passkey 確認・名簿・手動の出席・顔写真の閲覧・Cernere との即時同期。
// 顔写真は施設 LAN の中で職員の権限を持つ要求だけに 1 件ずつ返し、誰がどの生徒の写真を見たかを監査に残す。

#include <functional>
#include <string>
#include <vector>

#include "attestation/attestation.hpp"
#include "checkin/passkey_checkin.hpp"
#include "face/local_key.hpp"
#include "face/staff_session.hpp"
#include "lapilli/json.hpp"
#include "server/router.hpp"
#include "store/db.hpp"

namespace ostiarius::routes {

struct StaffRouteDeps {
    store::Store& db;
    face::StaffSessionStore& sessions;
    /** 出席を送らないインスタンス。 */
    checkin::PasskeyCheckinService& passkey;
    const face::LocalFaceKeys& keys;
    attestation::GatewayKey private_key;
    std::string lan_id;
    std::string facility_id;
    std::vector<std::string> staff_roles;
    double daily_override_limit = 0;
    checkin::AttendanceSender send_attendance;
    /** Cernere からの失効指示と同意の即時取り込み。戻りは応答の result。 */
    std::function<lapilli::Json()> sync_now;
};

/** 職員の権限 (`x-ostiarius-staff`) を持つ要求なら職員の user id。 */
std::optional<std::string> staff_actor(face::StaffSessionStore& sessions, const server::Request& request);

/** deps の参照は router より長く生きること。 */
void add_staff_routes(server::Router& router, const StaffRouteDeps& deps);

} // namespace ostiarius::routes
