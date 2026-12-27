// Domain: face-verification
#pragma once
// C-6 run_face_backup(db, options, now): 暗号化 DB を複製し、設定した世代数でローテートする。鍵ファイルは含めない
// (spec/plan/face-data-local-only.md §5)。パスは理由に載せない。
#include <filesystem>
#include <string>
#include <system_error>

#include "contracts/contract_runtime.hpp"

namespace ostiarius::contracts {
inline const auto run_face_backup_checks = augur::predicates(
    [](auto&, const auto& options, const auto&) -> augur::Verdict {
        if (options.backupDir.empty()) return augur::fail("backup directory is required");
        if (options.generations < 1) return augur::fail("at least one generation must be kept");
        return augur::pass();
    },
    [](const auto& result, auto&, const auto& options, const auto&) -> augur::Verdict {
        // 失敗 (媒体未接続など) は運用ログの担当で、契約違反にはしない。
        if (!result.ok || result.path.empty()) return augur::pass();
        std::error_code error;
        if (!std::filesystem::exists(result.path, error)) return augur::fail("backup file must exist after a successful run");
        std::int64_t copies = 0;
        for (const auto& entry : std::filesystem::directory_iterator(options.backupDir, error)) {
            const auto name = entry.path().filename().u8string();
            if (std::u8string_view(name) == u8"face-keys.json") return augur::fail("backup directory must not receive the key file");
            if (name.size() >= 3 && name.compare(name.size() - 3, 3, u8".db") == 0) ++copies;
        }
        if (copies > options.generations) return augur::fail("backup must keep at most the configured generations");
        return augur::pass();
    });
}
