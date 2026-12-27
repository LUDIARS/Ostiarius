// Domain: face-verification
#pragma once
// server/face/backup.ts の移植。施設内バックアップ (日次、直近 7 世代)。
//
// spec/plan/face-data-local-only.md §5:
//   - 複製するのは **暗号化 DB だけ**。鍵ファイルは含めない (DB と鍵を同じ媒体に置かない)。
//   - 復元時は Cernere の失効指示 30 日分を先に適用してから照合を再開する (revocation_since)。
// 複製は SQLite の `VACUUM INTO` (整合した断面を書き出す)。WAL の DB をファイル複製で持ち出すと
// 壊れた断面を掴むので使わない。Node 版はオンラインバックアップ API で、どちらも開ける普通の DB になる。

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>

#include "store/db.hpp"

namespace ostiarius::face {

struct FaceBackupOptions {
    /** 複製先 (OSTIARIUS_BACKUP_DIR)。施設内の USB / NAS を想定。 */
    std::filesystem::path backupDir;
    /** 鍵ファイルのあるディレクトリ (同一なら拒否する)。 */
    std::filesystem::path dataDir;
    /** 残す世代数 (既定 7)。 */
    std::int64_t generations = 7;
    /** 運用者向けの 1 行を書く。無ければ標準エラーへ。 */
    std::function<void(const std::string& line)> log;
};

struct FaceBackupResult {
    bool ok = false;
    /** 作成したバックアップのパス (失敗時は空)。 */
    std::filesystem::path path;
    /** ローテートで削除した世代数。 */
    std::int64_t rotated = 0;
    /** "backup_dir_equals_data_dir" / "backup_failed" */
    std::optional<std::string> reason;
};

/** `ostiarius-YYYYMMDDTHHMMSSZ.db` の時刻部分 (new Date(now).toISOString() から - : と小数秒を除いたもの)。 */
std::string backup_stamp(std::int64_t now);

/** 暗号化 DB を 1 世代複製し、古い世代を落とす。鍵ファイルは複製しない。 */
FaceBackupResult run_face_backup(store::Store& db, const FaceBackupOptions& options, std::int64_t now);

} // namespace ostiarius::face
