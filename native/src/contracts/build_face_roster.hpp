// Domain: face-verification
#pragma once
// C-4 build_face_roster(db, keys, model_id, now): 照合に載るのは state='active' かつ同意が有効 (未撤回・365 日以内)
// のテンプレートだけ (spec/feature/face-photo-seeded-enrollment.md §2)。roster の userId は理由に載せない。
#include <set>
#include <string>

#include "contracts/contract_runtime.hpp"

namespace ostiarius::contracts {
inline const auto build_face_roster_checks = augur::predicates(
    [](auto&, const auto&, const auto& model_id, const auto&) -> augur::Verdict {
        return model_id.empty() ? augur::fail("roster needs the sidecar model id") : augur::pass();
    },
    [](const auto& roster, auto& db, const auto&, const auto& model_id, const auto& now) -> augur::Verdict {
        if (roster.userIds.size() != roster.embeddings.size()) return augur::fail("roster ids and embeddings must pair up");
        std::set<std::string> matchable;
        for (const auto& row : db.list_face_templates()) {
            if (row.state != "active" || row.model_id != model_id) continue;
            if (!face::is_face_consent_usable(db.get_face_consent_copy(row.user_id), row.enrolled_at, now)) continue;
            matchable.insert(row.user_id);
        }
        for (const auto& user_id : roster.userIds) {
            if (!matchable.contains(user_id)) return augur::fail("roster must only carry active, consented templates");
        }
        return augur::pass();
    });
}
