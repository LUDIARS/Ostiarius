// Domain: cernere-integration
#pragma once
// 期限つきの資格情報を 1 つだけ持ち、期限が来たら取り直す。取得中に別の要求が来ても、同じ取得の結果を分け合う。
// 実行権を持って呼ぶ (取得の間は、取得する側の Fetch と待つ側の両方が手放す)。

#include <functional>
#include <future>
#include <optional>
#include <string>

#include "http_security/nonce.hpp"
#include "server/turn.hpp"

namespace ostiarius::cernere {

struct TimedToken {
    std::string token;
    double expires_at = 0;
};

class SharedToken {
public:
    /** acquire は取れなければ例外を投げる (待っている全員へ同じ例外が届く)。 */
    SharedToken(server::Turn& turn, http_security::Clock now, std::function<TimedToken()> acquire)
        : turn_(turn), now_(std::move(now)), acquire_(std::move(acquire)) {}

    std::string get();
    /** 相手が拒んだ資格情報を捨てる。 */
    void forget() { cached_.reset(); }

private:
    server::Turn& turn_;
    http_security::Clock now_;
    std::function<TimedToken()> acquire_;
    std::optional<TimedToken> cached_;
    std::shared_future<TimedToken> in_flight_;
};

} // namespace ostiarius::cernere
