// Domain: cernere-integration
#include "cernere/shared_token.hpp"

#include <exception>

namespace ostiarius::cernere {

std::string SharedToken::get() {
    if (cached_ && cached_->expires_at > static_cast<double>(now_())) return cached_->token;
    if (in_flight_.valid()) {
        const auto acquiring = in_flight_;
        const server::Turn::Release release(turn_);
        return acquiring.get().token;
    }
    std::promise<TimedToken> result;
    in_flight_ = result.get_future().share();
    try {
        auto acquired = acquire_();
        in_flight_ = {};
        result.set_value(acquired);
        cached_ = std::move(acquired);
        return cached_->token;
    } catch (...) {
        in_flight_ = {};
        result.set_exception(std::current_exception());
        throw;
    }
}

} // namespace ostiarius::cernere
