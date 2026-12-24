// Domain: face-verification
#pragma once
// server/routes/identity-face.ts の移植。kiosk のカメラ画像 1 枚を照合へ渡し、本人が確定したら出席を送る。

#include <string>
#include <string_view>

#include "attestation/attestation.hpp"
#include "checkin/passkey_checkin.hpp"
#include "face/verification_flow.hpp"
#include "kiosk/authorization.hpp"
#include "server/router.hpp"
#include "store/db.hpp"

namespace ostiarius::routes {

/** 1 フレームの上限 (kiosk は JPEG に縮めて送る)。 */
inline constexpr std::size_t kMaxFrameBytes = 200'000;

struct FaceRouteDeps {
    store::Store& db;
    face::FaceVerificationFlow& flow;
    kiosk::Authorization& authorization;
    attestation::GatewayKey private_key;
    std::string lan_id;
    std::string facility_id;
    checkin::AttendanceSender send_attendance;
};

/** `<prefix>/identity/face/frame`。deps の参照は router より長く生きること。 */
void add_face_routes(server::Router& router, std::string_view prefix, const FaceRouteDeps& deps);

} // namespace ostiarius::routes
