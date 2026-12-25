// Domain: face-verification
#include "cernere/face_sync.hpp"

#include <optional>
#include <vector>

#include "face/local_store.hpp"
#include "portus/url.hpp"
#include "portus/util.hpp"
#include "server/message.hpp"
#include "server/url_encode.hpp"

namespace ostiarius::cernere {

namespace {

using lapilli::Json;

struct Answer {
    int status = 0;
    /** 2xx のときだけ。 */
    std::optional<Json> body;
};

Answer get_json(const FaceSyncOptions& options, const std::string& path_and_query) {
    portus::Url base;
    if (!portus::parse_url(options.base_url, base)) throw std::runtime_error("Invalid URL");
    portus::FetchRequest request;
    request.timeout_ms = server::kSyncTimeoutMs;
    request.headers = {{"authorization", "Bearer " + options.service_token()}};
    const auto response = options.fetch(base.origin() + path_and_query, request);
    if (!response.ok()) return {response.status, std::nullopt};
    auto body = lapilli::json::try_parse(response.body);
    if (!body) throw std::runtime_error("応答が JSON ではありません");
    return {response.status, std::move(body)};
}

/** body[key] の配列を 1 件ずつ読み、読めたものだけを返す。object でも配列でもなければ例外。 */
template <typename Item, typename Read>
std::vector<Item> read_items(const Answer& answer, const char* key, const char* what, Read read) {
    if (!answer.body || !answer.body->is_structured()) {
        throw std::runtime_error(std::string(what) + " failed: HTTP " + std::to_string(answer.status));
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
        const auto answer = get_json(options, "/api/identity/face-revocations?facilityId=" + server::encode_uri_component(options.facility_id) +
                                                  "&since=" + server::encode_uri_component(portus::iso_time(static_cast<std::int64_t>(since))));
        if (answer.status == 404) {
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
        const auto answer = get_json(options, "/api/identity/face-consents?facilityId=" + server::encode_uri_component(options.facility_id));
        if (answer.status == 404) {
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
