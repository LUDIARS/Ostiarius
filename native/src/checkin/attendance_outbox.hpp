// Domain: attendance-delivery
#pragma once
// server/face/aedilis-outbox.ts の移植。kiosk で発行した出席の attestation を送り、届かなければ outbox で再送する。
// outbox は行き先ごとに `target` で分ける (同意撤回の再送も同じ表を使う)。

#include <string>
#include <string_view>

#include "checkin/passkey_checkin.hpp"
#include "server/fetch.hpp"
#include "store/db.hpp"

namespace ostiarius::checkin {

inline constexpr std::string_view kAttestationTarget = "aedilis:attest";

/** 記録されれば true。届かなければ outbox へ積んで false。出席以外の purpose は送らず、積みもしない。 */
bool deliver_attestation(store::Store& db, const AttendanceSender& send, const std::string& attestation);

/** 期限の来た出席を 1 回ずつ送り直す。成功で消し、失敗は間隔を延ばして持ち越す。出席用でない行は捨てる。 */
void retry_attendance_outbox(store::Store& db, const std::string& aedilis_base_url, const std::string& token, const server::Fetch& fetch);

} // namespace ostiarius::checkin
