// Domain: face-verification
#pragma once
// C-2 store_face_template(db, keys, input): テンプレートは封緘後の blob と key_id としてだけ永続層へ渡る
// (spec/plan/biometric-data-policy.md §1 / §5)。書いた行を読み直して平文でないことを確かめる。
#include "contracts/contract_runtime.hpp"

namespace ostiarius::contracts {
inline const auto store_face_template_checks = augur::predicates(
    [](auto&, const auto&, const auto& input) -> augur::Verdict {
        if (input.embedding.size() != 512) return augur::fail("template must be a 512d embedding");
        if (input.userId.empty()) return augur::fail("template must belong to a user");
        if (input.state != store::FaceTemplateState::pending && input.state != store::FaceTemplateState::active) {
            return augur::fail("stored state must be pending or active");
        }
        return augur::pass();
    },
    [](const auto&, auto& db, const auto&, const auto& input) -> augur::Verdict {
        const auto row = db.get_face_template(input.userId);
        if (!row) return augur::fail("stored template must be readable back");
        if (row->key_id.empty()) return augur::fail("stored template must record the sealing key id");
        // 平文 float32 をそのまま入れていないこと (封緘は nonce + ciphertext + tag で長さが増える)。
        if (row->template_enc.size() <= 512 * 4) return augur::fail("stored template must be sealed, not raw");
        return augur::pass();
    });
}
