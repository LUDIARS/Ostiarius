// Domain: face-verification
#include "face/backup.hpp"

#include <algorithm>
#include <cstdio>
#include <iostream>
#include <vector>

#include "config/config.hpp"
#include "face/local_key.hpp"
#include "contracts/contract_runtime.hpp" /* augur-inject:import:ea3d17d6 */
#include "../contracts/run_face_backup.hpp" /* augur-inject:contract-predicate:5b35eab7 */

namespace ostiarius::face {

namespace {

constexpr std::string_view kPrefix = "ostiarius-";
constexpr std::string_view kSuffix = ".db";

std::string utf8(const std::filesystem::path& path) {
    const auto u8 = path.u8string();
    return std::string(u8.begin(), u8.end());
}

void say(const FaceBackupOptions& options, const std::string& line) {
    if (options.log) return options.log(line);
    std::cerr << line << "\n";
}

std::filesystem::path from_utf8(std::string_view text) { return std::filesystem::path(std::u8string(text.begin(), text.end())); }

std::vector<std::string> entries_of(const std::filesystem::path& dir) {
    std::vector<std::string> names;
    for (const auto& entry : std::filesystem::directory_iterator(dir)) names.push_back(utf8(entry.path().filename()));
    return names;
}

/** 自分が作った世代だけを対象にする (媒体の他ファイルを消さない)。sort() は UTF-16 順だが、対象は ASCII の名前。 */
std::vector<std::string> generations_of(const std::filesystem::path& dir) {
    std::vector<std::string> names;
    for (auto& name : entries_of(dir)) {
        if (name.size() >= kPrefix.size() + kSuffix.size() && name.compare(0, kPrefix.size(), kPrefix) == 0 &&
            name.compare(name.size() - kSuffix.size(), kSuffix.size(), kSuffix) == 0) {
            names.push_back(std::move(name));
        }
    }
    std::sort(names.begin(), names.end());
    return names;
}

std::int64_t rotate(const std::filesystem::path& dir, std::int64_t generations) {
    const auto existing = generations_of(dir);
    const auto keep = static_cast<std::size_t>(std::max<std::int64_t>(0, generations));
    const std::size_t excess = existing.size() > keep ? existing.size() - keep : 0;
    for (std::size_t i = 0; i < excess; ++i) {
        std::error_code ignored;  // 媒体側の権限・取り外しは次回に持ち越す
        std::filesystem::remove(dir / from_utf8(existing[i]), ignored);
    }
    return static_cast<std::int64_t>(excess);
}

// 日数から暦日 (H. Hinnant の civil_from_days)。
void civil_from_days(std::int64_t days, std::int64_t& year, unsigned& month, unsigned& day) {
    days += 719468;
    const std::int64_t era = (days >= 0 ? days : days - 146096) / 146097;
    const auto doe = static_cast<unsigned>(days - era * 146097);
    const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const unsigned mp = (5 * doy + 2) / 153;
    day = doy - (153 * mp + 2) / 5 + 1;
    month = mp < 10 ? mp + 3 : mp - 9;
    year = static_cast<std::int64_t>(yoe) + era * 400 + (month <= 2 ? 1 : 0);
}

} // namespace

std::string backup_stamp(std::int64_t now) {
    constexpr std::int64_t day_ms = 86'400'000;
    const std::int64_t days = now >= 0 ? now / day_ms : -((-now + day_ms - 1) / day_ms);
    const std::int64_t in_day = now - days * day_ms;
    std::int64_t year = 0;
    unsigned month = 0;
    unsigned day = 0;
    civil_from_days(days, year, month, day);
    char buffer[96]; // どの値でも切れない長さ
    std::snprintf(buffer, sizeof buffer, "%04lld%02u%02uT%02lld%02lld%02lldZ", static_cast<long long>(year), month, day,
                  static_cast<long long>(in_day / 3'600'000), static_cast<long long>(in_day / 60'000 % 60),
                  static_cast<long long>(in_day / 1000 % 60));
    return buffer;
}

FaceBackupResult run_face_backup(store::Store& db, const FaceBackupOptions& options, std::int64_t now) { return ::augur::invoke_observed(::augur::ContractSpec{"C-6", "f4a82bc4", "src/face/backup.cpp:91"}, ostiarius::contracts::run_face_backup_checks, [&]() -> FaceBackupResult { /* augur-inject:contract-wrap:f4a82bc4 */
    const auto backup_dir = config::resolve_path(options.backupDir);
    if (backup_dir == config::resolve_path(options.dataDir)) {
        say(options, "[ostiarius] OSTIARIUS_BACKUP_DIR が OSTIARIUS_DATA と同じです — 鍵と DB を同じ媒体に置かないでください");
        return {false, {}, 0, "backup_dir_equals_data_dir"};
    }
    std::filesystem::create_directories(backup_dir);
    const auto names = entries_of(backup_dir);
    if (std::find(names.begin(), names.end(), std::string(kFaceKeyFileName)) != names.end()) {
        say(options, "[ostiarius] バックアップ先に鍵ファイルがあります — 鍵は別媒体へ移してください");
    }
    const auto path = backup_dir / from_utf8(std::string(kPrefix) + backup_stamp(now) + std::string(kSuffix));
    try {
        db.backup_to(path);
    } catch (const std::exception& error) {
        say(options, std::string("[ostiarius] バックアップに失敗: ") + error.what());
        return {false, {}, 0, "backup_failed"};
    }
    const auto rotated = rotate(backup_dir, options.generations);
    std::error_code ignored;
    const auto size = std::filesystem::file_size(path, ignored);
    say(options, "[ostiarius] バックアップを作成: " + utf8(path) + " (" + std::to_string(size) + " bytes, 古い世代 " + std::to_string(rotated) + " 件を削除)");
    return {true, path, rotated, std::nullopt};
}, db, options, now); /* augur-inject:contract-end:f4a82bc4 */ }

} // namespace ostiarius::face
