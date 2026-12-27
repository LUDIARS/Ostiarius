// Domain: face-verification
#pragma once
// C-5 store_face_photo(db, keys, input): 顔写真はテンプレートと別鍵で封緘して保存する
// (spec/plan/biometric-data-policy.md §1.1)。写真バイトは理由に載せない。
#include "contracts/contract_runtime.hpp"

namespace ostiarius::contracts {
inline const auto store_face_photo_checks = augur::predicates(
    [](auto&, const auto&, const auto& input) -> augur::Verdict {
        if (input.userId.empty()) return augur::fail("photo must belong to a user");
        if (input.bytes.empty()) return augur::fail("photo must carry bytes");
        return augur::pass();
    },
    // 戻り値の無い関数なので post は引数だけを受け取る。
    [](auto& db, const auto& keys, const auto& input) -> augur::Verdict {
        const auto row = db.get_face_photo(input.userId);
        if (!row) return augur::fail("stored photo must be readable back");
        if (row->key_id != keys.photo_key().keyId) return augur::fail("photo must be sealed with the photo key");
        if (row->key_id == keys.template_key().keyId) return augur::fail("photo key must differ from the template key");
        if (row->photo_enc == input.bytes) return augur::fail("stored photo must be sealed, not raw");
        return augur::pass();
    });
}
