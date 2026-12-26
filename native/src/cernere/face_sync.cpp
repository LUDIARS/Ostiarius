// Domain: face-verification
#include "cernere/face_sync.hpp"

#include <optional>
#include <vector>

#include "face/local_store.hpp"
#include "portus/util.hpp"
#include "server/message.hpp"

namespace ostiarius::cernere {

namespace {

using lapilli::Json;

IdentityAnswer ask(const FaceSyncOptions& options, IdentityCommand command, Json payload) {
    return options.call(command, payload, std::chrono::milliseconds(server::kSyncTimeoutMs));
}

/** body[key] の配列を 1 件ずつ読み、読めたものだけを返す。object でも配列でもなければ例外。 */
template <typename Item, typename Read>
std::vector<Item> read_items(const IdentityAnswer& answer, const char* key, const char* what, Read read) {
    if (!answer.body || !answer.body->is_structured()) {
        throw std::runtime_error(std::string(what) + " failed: " + answer.failure);
    }
    std::vector<Item> out;
    const auto* items = server::field(answer.body, key);
    if (!items || !items->is_array()) return out;
    for (const auto& item : *items) {
        if (auto parsed = read(item)) out.push_back(std::move(*parsed));
    }
    return out;
}

FacePullResult pull_revocations(const FaceSyncOptions& options) {
    const std::int64_t now = options.db.now();
    const double since = face::revocation_since(options.db, face::kRevocationLookbackMs, now);
    try {
        const auto answer = ask(options, IdentityCommand::face_revocations,
                                Json{{"facilityId", options.facility_id}, {"since", portus::iso_time(static_cast<std::int64_t>(since))}});
        if (answer.is_unknown) {
            options.log("[ostiarius] Cernere に face-revocations がまだありません — ローカル正本のまま継続します");
            return {false, true, 0};
        }
        const auto revocations = read_items<face::FaceRevocation>(answer, "revocations", "face revocations", [&](const Json& item) {
            return face::to_face_revocation(item, options.db.now());
        });
        const auto applied = face::apply_face_revocations(options.db, revocations);
        // 取得中に書かれた行を落とさないよう、少し巻き戻した位置を次の開始にする。
        options.db.set_sync_state(std::string(face::kRevocationSinceKey), std::to_string(now - face::kRevocationSinceOverlapMs));
        if (applied > 0) options.log("[ostiarius] 失効指示を適用しました: " + std::to_string(applied) + " 件の顔登録を削除");
        return {true, false, applied};
    } catch (const std::exception& error) {
        options.log(std::string("[ostiarius] 失効指示の取得に失敗: ") + error.what() + " — 次回の同期で再試行します");
        return {};
    }
}

FacePullResult pull_consents(const FaceSyncOptions& options) {
    try {
        const auto answer = ask(options, IdentityCommand::face_consents, Json{{"facilityId", options.facility_id}});
        if (answer.is_unknown) {
            options.log("[ostiarius] Cernere に face-consents がまだありません — 同意の写しは enroll 時の記録で判定します");
            return {false, true, 0};
        }
        const auto consents = read_items<store::FaceConsentCopyRecord>(answer, "consents", "face consents", [&](const Json& item) {
            return face::to_face_consent(item, options.db.now());
        });
        return {true, false, face::apply_face_consents(options.db, consents)};
    } catch (const std::exception& error) {
        options.log(std::string("[ostiarius] 同意の取得に失敗: ") + error.what() + " — 前回の写しで継続します");
        return {};
    }
}

} // namespace

Json FacePullResult::to_json() const { return Json{{"ok", ok}, {"unsupported", unsupported}, {"applied", applied}}; }

Json FaceSyncResult::to_json() const { return Json{{"revocations", revocations.to_json()}, {"consents", consents.to_json()}}; }

FaceSyncResult sync_face_data(const FaceSyncOptions& options) {
    FaceSyncResult out;
    out.revocations = pull_revocations(options);
    out.consents = pull_consents(options);
    return out;
}

} // namespace ostiarius::cernere
