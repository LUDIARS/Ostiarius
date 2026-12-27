// Domain: process-chain
#pragma once
// 画面から始めたチェーンの続きを読む口と、取り消す口 (AIFormat protocol/chain-carriage.md「画面: HTTPS」)。

#include "chain/screen_chains.hpp"
#include "face/staff_session.hpp"
#include "server/router.hpp"

namespace ostiarius::routes {

struct ChainRouteDeps {
    /** 職員が始めるチェーン。 */
    chain::ScreenChains& staff_chains;
    /** ログイン前の画面が、鍵で始めるチェーン。 */
    chain::ScreenChains& guest_chains;
    face::StaffSessionStore& staff;
};

/** deps の参照は router より長く生きること。 */
void add_chain_routes(server::Router& router, const ChainRouteDeps& deps);

} // namespace ostiarius::routes
