// Domain: face-verification
#pragma once
// server/face/local-store.ts・consent-policy.ts・template-roster.ts・matcher.ts・revocation-sync.ts (適用部分) の移植。
// 顔データ (テンプレート・写真・同意の写し) の **ローカル正本** への読み書きと、照合 roster の構築。
//
// 「平文 ⇄ 封緘済み blob」の境界をここ 1 か所に閉じる:
//   - 書き込み: 平文を受け取り封緘してから Store へ渡す
//   - 読み出し: blob を key_id で開いて平文を返す (開けない行は nullopt。生体情報を露出させない)
//   - 削除    : テンプレート・写真・同意の写しを常に同時に消す
// Cernere からの取得 (HTTP) は段5。ここは受け取った後の適用だけを持つ。

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "face/local_key.hpp"
#include "lapilli/json.hpp"
#include "store/db.hpp"

namespace ostiarius::face {

struct StoreTemplateInput {
    std::string userId;
    std::string facilityId;
    std::vector<float> embedding;
    std::string modelId;
    double quality = 0;
    /** 写真由来は pending、職員立会い enroll と昇格後は active。 */
    store::FaceTemplateState state = store::FaceTemplateState::pending;
    std::optional<std::string> consentId;
    std::optional<std::string> enrolledBy;
    std::optional<std::int64_t> version;
    std::optional<std::int64_t> enrolledAt;
};

struct StorePhotoInput {
    std::string userId;
    std::string facilityId;
    Bytes bytes;
    std::string contentType;
    std::optional<std::string> consentId;
    std::optional<std::int64_t> createdAt;
};

struct StoredFacePhoto {
    Bytes bytes;
    std::string contentType;
    std::int64_t createdAt = 0;
};

struct ReadFaceTemplate {
    store::FaceTemplateRow row;
    std::vector<float> embedding;
};

/** テンプレートを封緘して保存し、付与した version を返す。 */
std::int64_t store_face_template(store::Store& db, const LocalFaceKeys& keys, const StoreTemplateInput& input);
std::optional<ReadFaceTemplate> read_face_template(store::Store& db, const LocalFaceKeys& keys, const std::string& user_id);
/** 写真由来 pending を職員の承認で active にする。 */
bool activate_face_template(store::Store& db, const std::string& user_id);
void store_face_photo(store::Store& db, const LocalFaceKeys& keys, const StorePhotoInput& input);
std::optional<StoredFacePhoto> read_face_photo(store::Store& db, const LocalFaceKeys& keys, const std::string& user_id);
void store_face_consent_copy(store::Store& db, const store::FaceConsentCopyRecord& input);
/** 1 人分の顔登録を物理削除する。削除経路はすべてここを通す。 */
store::FaceSubjectRowCounts delete_face_registration(store::Store& db, const std::string& user_id);

// --- 同意 (consent-policy.ts) ---
/** Cernere を使わない運用 (consentSource = local) の同意の版と文面。Cernere を使うときは Cernere が配る版と文面を示す。 */
inline constexpr std::string_view kFaceConsentPolicyVersion = "face-local-v2";
inline constexpr std::string_view kFaceConsentText =
    "顔の特徴データ (テンプレート) と、職員が本人確認に使う顔写真 1 枚を保存します。"
    "保存先はこの施設の kiosk 端末のみで、施設の外 (クラウド) へは出しません。"
    "写真を見るのは施設内の職員の名簿・出席確認画面と本人だけで、kiosk の待機画面には表示しません。"
    "照合のために撮影した映像は保存しません。同意は 365 日で再確認し、いつでも撤回できます。";
inline constexpr std::int64_t kFaceConsentMaxAgeMs = 365LL * 24 * 60 * 60 * 1000;
/** 照合に載せてよいか (同意の観点だけ)。写しが無ければ enroll 時刻を同意時刻とみなす。 */
bool is_face_consent_usable(const std::optional<store::FaceConsentCopyRow>& consent, std::int64_t enrolled_at, std::int64_t now);

// --- 照合 (matcher.ts / template-roster.ts) ---
struct FaceRoster {
    std::vector<std::string> userIds;
    std::vector<std::vector<float>> embeddings;
};

struct FaceMatch {
    std::string userId;
    double score = 0;
    double runnerUp = -1;
};

/** 載せるのは active・同意が有効・modelId 一致・開ける行だけ。 */
FaceRoster build_face_roster(store::Store& db, const LocalFaceKeys& keys, const std::string& model_id, std::int64_t now);
/** Float32 の要素を double で積む (Node 版の number と同じ計算順)。 */
double cosine_similarity(const std::vector<float>& left, const std::vector<float>& right);
std::optional<FaceMatch> find_face_match(const std::vector<float>& embedding, const FaceRoster& roster);

/** 同じ人が 3 回続けて閾値・差分を満たしたら確定する。 */
class ConsecutiveFaceVote {
public:
    std::optional<std::string> add(const std::optional<FaceMatch>& candidate, double threshold, double margin);
    void reset();

private:
    std::optional<std::string> user_id_;
    int count_ = 0;
};

// --- 失効指示と同意の適用 (revocation-sync.ts) ---
struct FaceRevocation {
    std::string userId;
    std::string facilityId;
    std::string reason;
    std::int64_t at = 0;
};

inline constexpr std::string_view kRevocationSinceKey = "face_revocations_since";
inline constexpr std::int64_t kRevocationLookbackMs = 30LL * 24 * 60 * 60 * 1000;
inline constexpr std::int64_t kRevocationSinceOverlapMs = 60'000;

/** Cernere が返す時刻 (epoch ms の数か ISO 8601 の文字列) をミリ秒にする。読めなければ nullopt。 */
std::optional<std::int64_t> cernere_time(const lapilli::Json* value);
/** Cernere の応答 1 件を読む (userId が空・形違いは nullopt)。欠けた at は now。 */
std::optional<FaceRevocation> to_face_revocation(const lapilli::Json& value, std::int64_t now);
/** revokedAt が付いていれば、時刻として読めなくても失効として扱う。 */
std::optional<store::FaceConsentCopyRecord> to_face_consent(const lapilli::Json& value, std::int64_t now);
/** 失効指示の開始位置。未記録なら 30 日前 (バックアップ復元時の全量適用)。 */
double revocation_since(store::Store& db, std::int64_t lookback_ms, std::int64_t now);
/** 1 件につきテンプレート・写真・同意の写しを同時に物理削除する。戻りは実際に何か消えた件数。 */
std::int64_t apply_face_revocations(store::Store& db, const std::vector<FaceRevocation>& revocations);
/**
 * 同意の全量を適用する。戻りは処理件数。
 * 同じ人の同意は版を切り替えるたびに 1 件ずつ残るので、人ごとにまとめて決める。
 * 有効な同意があれば最も新しいものを写し、1 件も無ければ登録ごと削除する。
 */
std::int64_t apply_face_consents(store::Store& db, const std::vector<store::FaceConsentCopyRecord>& consents);

} // namespace ostiarius::face
