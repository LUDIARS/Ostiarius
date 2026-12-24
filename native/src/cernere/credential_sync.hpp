// Domain: cernere-integration
#pragma once
// server/cernere-sync.ts の移植。Cernere の passkey 公開鍵を取り込み、以後の assertion を会場だけで検証できるようにする。
// 届かなければ前回のキャッシュで続ける (警告だけ)。
// Node 版と違い、この会場の所属者だけを受け取る (spec/interface/cernere-passkey-export.md)。

#include <cstdint>
#include <functional>
#include <memory>
#include <string>

#include "cernere/service_token.hpp"
#include "server/periodic.hpp"
#include "store/db.hpp"

namespace ostiarius::cernere {

struct CredentialSyncOptions {
    store::Store& db;
    std::string base_url;
    ServiceTokenProvider service_token;
    /** Cernere の組織 UUID (小文字)。 */
    std::string facility_id;
    server::Fetch fetch;
    std::function<void(const std::string& line)> log;
};

/** 1 回分の取り込み。戻りは取り込んだ件数、失敗は -1。実行権を持って呼ぶ。 */
std::int64_t sync_credentials(const CredentialSyncOptions& options);

struct CernereSyncSchedule {
    /** OSTIARIUS_SYNC_INTERVAL_MS。1 秒より短い値と数でない値は 1 秒にする。 */
    double interval_ms = 0;
    /** 1 回分の仕事。 */
    std::function<void()> sync;
};

/** 起動時に 1 回、以後は間隔ごとに動かす。返した値を捨てると止まる (動いている回の終わりは待つ)。 */
std::unique_ptr<server::PeriodicJob> start_cernere_sync(CernereSyncSchedule schedule);

} // namespace ostiarius::cernere
