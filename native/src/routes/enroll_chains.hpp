// Domain: face-verification
#pragma once
// 顔の登録の始め・撮り直しの始め・同意の記録を、段の見えるチェーンで受ける (spec/interface/staff-enroll.md)。
// 口は今の POST と同じで、ctx の付いた要求だけがこちらへ来る。

#include <cstdint>

#include "chain/screen_chains.hpp"
#include "routes/enroll_routes.hpp"

namespace ostiarius::routes {

inline constexpr std::uint16_t kEnrollStartOperation = 0x1001;
inline constexpr std::uint16_t kEnrollConsentOperation = 0x1002;
inline constexpr std::uint16_t kReenrollStartOperation = 0x1003;

/** deps の参照は chains より長く生きること。 */
void add_enroll_chains(chain::ScreenChains& chains, const EnrollRouteDeps& deps);

} // namespace ostiarius::routes
