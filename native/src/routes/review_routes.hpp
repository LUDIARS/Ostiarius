// Domain: face-verification
#pragma once
// server/routes/identity-review.ts の移植。写真由来の pending テンプレートを職員が審査する (候補の一覧・撮り直し・承認・却下)。

#include "cernere/consent_client.hpp"
#include "cernere/student_auth.hpp"
#include "chain/screen_chains.hpp"
#include "face/review.hpp"
#include "face/staff_session.hpp"
#include "server/router.hpp"

namespace ostiarius::routes {

struct ReviewRouteDeps {
    face::StaffSessionStore& staff;
    face::ReviewDeps review;
    face::ReviewRoster roster;
    cernere::StudentAuth student_auth;
    cernere::ConsentClient consent;
    bool uses_cernere_consent = true;
    /** ctx の付いた撮り直しの要求を受けるチェーン。 */
    chain::ScreenChains* chains = nullptr;
};

/** deps の参照は router より長く生きること。 */
void add_review_routes(server::Router& router, const ReviewRouteDeps& deps);

} // namespace ostiarius::routes
