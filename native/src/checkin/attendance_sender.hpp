// Domain: attendance-delivery
#pragma once
// server/attendance-delivery.ts の移植。出席用の attestation を Aedilis へ送り、記録された結果だけを返す。
// 資格情報は Ostiarius に留まり、ブラウザには結果だけが渡る。

#include <string>

#include "checkin/passkey_checkin.hpp"
#include "server/fetch.hpp"

namespace ostiarius::checkin {

/** token は Aedilis の gateway token。出席以外の purpose は送らない。 */
AttendanceSender make_attendance_sender(std::string aedilis_base_url, std::string token, server::Fetch fetch);

} // namespace ostiarius::checkin
