// Domain: face-verification
#pragma once
// C-1 load_local_face_keys(data_dir, now): 鍵は kiosk ホスト内で生成し、用途ごとに別の 32 byte 鍵を返す
// (spec/plan/face-data-local-only.md §3)。理由文字列に鍵・パスを載せない。
#include "contracts/contract_runtime.hpp"

namespace ostiarius::contracts {
inline const auto load_local_face_keys_checks = augur::predicates(
    [](const auto& data_dir, const auto&) -> augur::Verdict {
        return data_dir.empty() ? augur::fail("data directory is required") : augur::pass();
    },
    [](const auto& keys, const auto&, const auto&) -> augur::Verdict {
        if (keys.template_key().key.size() != 32) return augur::fail("template key must be 32 bytes");
        if (keys.photo_key().key.size() != 32) return augur::fail("photo key must be 32 bytes");
        if (keys.template_key().keyId.empty() || keys.photo_key().keyId.empty()) return augur::fail("each key must carry a key id");
        if (keys.template_key().keyId == keys.photo_key().keyId) return augur::fail("template and photo keys must be separate");
        return augur::pass();
    });
}
