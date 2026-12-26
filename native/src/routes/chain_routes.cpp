// Domain: process-chain
#include "routes/chain_routes.hpp"

#include "routes/staff_routes.hpp"

namespace ostiarius::routes {

void add_chain_routes(server::Router& router, const ChainRouteDeps& deps) {
    router.get("/api/chains/:chain/:call", [deps](server::Context& context) {
        return deps.chains.read(context.param("chain"), context.param("call"), context.query, staff_actor(deps.staff, context.request));
    });
    router.post("/api/chains/:chain/:call/cancel", [deps](server::Context& context) {
        return deps.chains.cancel(context.param("chain"), context.param("call"), context.request.body, staff_actor(deps.staff, context.request));
    });
}

} // namespace ostiarius::routes
