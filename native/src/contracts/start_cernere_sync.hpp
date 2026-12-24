// Domain: cernere-integration
#pragma once
// C-9 start_cernere_sync(schedule): 停止時に同期も止められるよう、止め方 (捨てると止まる値) を必ず返す。
#include "contracts/contract_runtime.hpp"

namespace ostiarius::contracts {
inline const auto start_cernere_sync_checks = augur::predicates(
    [](const auto& schedule) -> augur::Verdict {
        return schedule.interval_ms > 0 ? augur::pass() : augur::fail("a positive sync interval is required");
    },
    [](const auto& job, const auto&) -> augur::Verdict {
        return job != nullptr ? augur::pass() : augur::fail("start_cernere_sync must return a job that stops when released");
    });
}
