// Domain: checkin-verification
#pragma once
// 来場者の端末の出席を、段の見えるチェーンで受ける (spec/interface/checkin.md)。本人の確かめと、Aedilis の記録を別々に知らせる。
// 口は今の POST と同じで、ctx の付いた要求だけがこちらへ来る。持ち主は、画面が作った鍵。

#include <cstdint>

#include "chain/screen_chains.hpp"
#include "checkin/login_checkin.hpp"
#include "checkin/passkey_checkin.hpp"
#include "server/turn.hpp"

namespace ostiarius::routes {

inline constexpr std::uint16_t kPasskeyFinishOperation = 0x1004;
inline constexpr std::uint16_t kSessionCheckinOperation = 0x1005;

/** passkey は chains より長く生きること。 */
void add_passkey_checkin_chain(chain::ScreenChains& chains, checkin::PasskeyCheckinService& passkey);

struct SessionCheckinChainDeps {
    checkin::LoginCheckinDeps login;
    checkin::AttendanceSender send_attendance;
    server::Turn& turn;
};
/** deps の参照は chains より長く生きること。 */
void add_session_checkin_chain(chain::ScreenChains& chains, const SessionCheckinChainDeps& deps);

} // namespace ostiarius::routes
