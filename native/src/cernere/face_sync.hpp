// Domain: face-verification
#pragma once
// server/face/revocation-sync.ts の移植 (Cernere からの取得)。失効指示と同意の写しを取り込む。受け取った後の適用は face/local_store。
// Cernere に API がまだ無い (404) ときと通信断のときは、前回の状態で運用を続ける。

#include <cstdint>
#include <functional>
#include <string>

#include "cernere/service_token.hpp"
#include "lapilli/json.hpp"
#include "store/db.hpp"

namespace ostiarius::cernere {

struct FacePullResult {
    bool ok = false;
    /** Cernere にその API がまだ無い。 */
    bool unsupported = false;
    std::int64_t applied = 0;

    lapilli::Json to_json() const;
};

struct FaceSyncResult {
    FacePullResult revocations;
    FacePullResult consents;

    lapilli::Json to_json() const;
};

struct FaceSyncOptions {
    store::Store& db;
    std::string base_url;
    ServiceTokenProvider service_token;
    std::string facility_id;
    server::Fetch fetch;
    std::function<void(const std::string& line)> log;
};

/** 定期同期と職員の即時 sync が呼ぶ入口。実行権を持って呼ぶ。 */
FaceSyncResult sync_face_data(const FaceSyncOptions& options);

} // namespace ostiarius::cernere
