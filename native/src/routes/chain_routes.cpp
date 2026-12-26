// Domain: process-chain
#include "routes/chain_routes.hpp"

#include "routes/staff_routes.hpp"

namespace ostiarius::routes {

namespace {

struct Owned {
    chain::ScreenChains& chains;
    std::optional<std::string> owner;
};

/** 職員の資格があればその職員、無ければ画面の鍵。 */
Owned owner_of(const ChainRouteDeps& deps, const server::Request& request) {
    if (auto staff = staff_actor(deps.staff, request)) return {deps.staff_chains, std::move(staff)};
    return {deps.guest_chains, chain::owner_of_chain_key(request.header(chain::kChainKeyHeader))};
}

} // namespace

void add_chain_routes(server::Router& router, const ChainRouteDeps& deps) {
    router.get("/api/chains/:chain/:call", [deps](server::Context& context) {
        const auto [chains, owner] = owner_of(deps, context.request);
        return chains.read(context.param("chain"), context.param("call"), context.query, owner);
    });
    router.post("/api/chains/:chain/:call/cancel", [deps](server::Context& context) {
        const auto [chains, owner] = owner_of(deps, context.request);
        return chains.cancel(context.param("chain"), context.param("call"), context.request.body, owner);
    });
}

} // namespace ostiarius::routes
