// Domain: face-verification
#pragma once
// C-3 apply_face_revocations(db, revocations): 失効指示はテンプレート・写真・同意の写しを同時に物理削除する
// (spec/plan/biometric-data-policy.md §3)。適用後に残骸が無いことを確かめる。userId は理由に載せない。
#include "contracts/contract_runtime.hpp"

namespace ostiarius::contracts {
inline const auto apply_face_revocations_checks =
    augur::post_only([](const auto&, auto& db, const auto& revocations) -> augur::Verdict {
        for (const auto& revocation : revocations) {
            if (revocation.userId.empty()) continue;
            const auto remaining = db.count_face_subject_rows(revocation.userId);
            if (remaining.templates > 0) return augur::fail("revoked user must keep no template");
            if (remaining.photos > 0) return augur::fail("revoked user must keep no photo");
            if (remaining.consents > 0) return augur::fail("revoked user must keep no consent copy");
        }
        return augur::pass();
    });
}
