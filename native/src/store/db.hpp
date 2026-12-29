// Domain: credential-cache
#pragma once
// server/db.ts の移植。Ostiarius の永続層 (SQLite、lapilli::sqlite)。
//
// 2 種類のデータを持つ:
//   - Cernere から同期した passkey 公開鍵の **キャッシュ** (正本は Cernere)
//   - 顔テンプレート・顔写真・同意の写しという **施設の正本** (spec/plan/face-data-local-only.md)。
//     テンプレートと写真は封緘済み blob と `key_id` としてのみ入る。平文を列に入れない。
//
// スキーマ・SQL は Node 版と同じ文字列で、Node 版が作った DB をそのまま開ける (逆も同じ)。
// migration は CREATE IF NOT EXISTS のみ。列の追加は ALTER ADD COLUMN を後付けする。
//
// lapilli::sqlite の接続は 1 スレッド用なので、Store は内部の mutex で直列化する (Node 版は単一スレッド)。
// Date.now() を使う箇所は Clock で差し替えられる (テストの突き合わせ用)。

#include <cstdint>
#include <filesystem>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "lapilli/sqlite.hpp"

namespace ostiarius::store {

using Bytes = std::vector<std::uint8_t>;
using Clock = std::function<std::int64_t()>;

/** Date.now() (ms)。 */
std::int64_t system_now_ms();

struct CredentialRow {
    std::string user_id;
    std::string credential_id;  // base64url (WebAuthn の credential.id)
    std::string public_key;     // base64 (COSE)
    std::int64_t counter = 0;
    std::string transports;     // JSON 配列
    std::int64_t synced_at = 0;
    std::string roles;          // JSON 配列
};

/** 出席照合に載る状態。pending は職員が昇格するまで照合に使わない。 */
enum class FaceTemplateState { pending, active, revoked };
std::string_view to_string(FaceTemplateState state) noexcept;
std::optional<FaceTemplateState> face_template_state_from(std::string_view text) noexcept;

struct FaceTemplateRow {
    std::string user_id;
    std::string facility_id;
    Bytes template_enc;
    std::string key_id;
    std::string model_id;
    double quality = 0;
    std::int64_t version = 0;
    /** 列の文字列そのまま (Node 版は検査しない)。 */
    std::string state;
    std::optional<std::string> consent_id;
    std::optional<std::string> enrolled_by;
    std::int64_t enrolled_at = 0;
    std::optional<std::int64_t> revoked_at;
    std::optional<std::string> revoke_reason;
};

struct FacePhotoRow {
    std::string user_id;
    std::string facility_id;
    Bytes photo_enc;
    std::string key_id;
    std::string content_type;
    std::optional<std::string> consent_id;
    std::int64_t created_at = 0;
};

/** Cernere 正本の同意記録の写し。 */
struct FaceConsentCopyRow {
    std::string user_id;
    std::string consent_id;
    std::string policy_version;
    std::int64_t at = 0;
    std::optional<std::int64_t> revoked_at;
};

struct OutboxRow {
    std::int64_t id = 0;
    std::string target;
    std::string payload;
    std::int64_t attempts = 0;
    std::int64_t next_at = 0;
};

struct VerificationEventRow {
    std::int64_t id = 0;
    std::int64_t at = 0;
    std::string kind;
    std::optional<std::string> method;
    std::string outcome;
    std::optional<std::string> subject_user;
    std::optional<std::string> actor_user;
    std::optional<std::string> session_id;
    std::optional<double> top1_score;
    std::optional<double> liveness;
    std::optional<std::string> reason;
    std::optional<std::int64_t> sent_at;
};

/** 1 人分の顔データの残り行数。 */
struct FaceSubjectRowCounts {
    std::int64_t templates = 0;
    std::int64_t photos = 0;
    std::int64_t consents = 0;
    bool operator==(const FaceSubjectRowCounts&) const = default;
};

/** 封緘済みテンプレート 1 件 (平文はここへ来ない)。 */
struct FaceTemplateRecord {
    std::string userId;
    std::string facilityId;
    Bytes templateEnc;
    std::string keyId;
    std::string modelId;
    double quality = 0;
    std::int64_t version = 0;
    FaceTemplateState state = FaceTemplateState::pending;
    std::optional<std::string> consentId;
    std::optional<std::string> enrolledBy;
    std::int64_t enrolledAt = 0;
};

struct FacePhotoRecord {
    std::string userId;
    std::string facilityId;
    Bytes photoEnc;
    std::string keyId;
    std::string contentType;
    std::optional<std::string> consentId;
    std::int64_t createdAt = 0;
};

struct FaceConsentCopyRecord {
    std::string userId;
    std::string consentId;
    std::string policyVersion;
    std::int64_t at = 0;
    std::optional<std::int64_t> revokedAt;
};

struct FaceEvent {
    std::string outcome;
    std::optional<std::string> method;
    std::optional<std::string> subjectUser;
    std::optional<std::string> actorUser;
    std::optional<std::string> sessionId;
    std::optional<double> score;
    std::optional<double> liveness;
    std::optional<std::string> reason;
    /** 既定 'verify'。 */
    std::optional<std::string> kind;
};

struct CredentialInput {
    std::string userId;
    std::string credentialId;
    std::string publicKey;
    std::int64_t counter = 0;
    std::vector<std::string> transports;
    std::vector<std::string> roles;
};

struct StateChangeOptions {
    std::optional<std::int64_t> at;
    std::optional<std::string> reason;
};

// Thread-safety: thread-safe。公開の関数は 1 つの mutex で順に動く。渡した時刻の関数 (Clock) から Store を呼ばない (再入できない)。
class Store {
public:
    /** openDb: 親ディレクトリを作り、WAL で開いてスキーマを揃える。 */
    static Store open(const std::filesystem::path& db_path, Clock now = system_now_ms);

    Store(Store&&) noexcept;
    Store& operator=(Store&&) noexcept;
    ~Store();

    // --- 顔テンプレート ---
    void upsert_face_template(const FaceTemplateRecord& row);
    std::optional<FaceTemplateRow> get_face_template(const std::string& user_id);
    std::vector<FaceTemplateRow> list_face_templates(std::optional<FaceTemplateState> state = std::nullopt);
    bool set_face_template_state(const std::string& user_id, FaceTemplateState state, const StateChangeOptions& options = {});
    void delete_face_template(const std::string& user_id);
    std::int64_t count_face_templates(std::optional<FaceTemplateState> state = std::nullopt);
    std::vector<std::string> list_face_user_ids();

    // --- 顔写真 ---
    void upsert_face_photo(const FacePhotoRecord& row);
    std::optional<FacePhotoRow> get_face_photo(const std::string& user_id);
    void delete_face_photo(const std::string& user_id);
    std::vector<std::string> list_face_photo_user_ids();

    // --- 同意の写し ---
    void upsert_face_consent_copy(const FaceConsentCopyRecord& row);
    std::optional<FaceConsentCopyRow> get_face_consent_copy(const std::string& user_id);
    std::vector<FaceConsentCopyRow> list_face_consent_copies();

    /** 1 人分の顔データをまとめて物理削除する (1 トランザクション)。戻りは削除前の行数。 */
    FaceSubjectRowCounts purge_face_subject(const std::string& user_id);
    FaceSubjectRowCounts count_face_subject_rows(const std::string& user_id);

    // --- 運用状態 ---
    std::optional<std::string> get_sync_state(const std::string& key);
    void set_sync_state(const std::string& key, const std::string& value);

    // --- 監査イベント (画像・テンプレートを含まない) ---
    void record_face_event(const FaceEvent& event);
    void record_verification_issued(const std::string& method, const std::string& subject_user,
                                    const std::optional<std::string>& session_id);
    std::int64_t count_staff_overrides_since(const std::string& actor_user, std::int64_t since);
    void rotate_face_events(double retention_days);
    std::vector<VerificationEventRow> list_verification_events();

    // --- outbox ---
    void enqueue_outbox(const std::string& target, const std::string& payload);
    std::vector<OutboxRow> list_due_outbox(std::optional<std::int64_t> now = std::nullopt);
    void acknowledge_outbox(std::int64_t id);
    void defer_outbox(const OutboxRow& row);
    std::int64_t count_outbox();

    // --- passkey 公開鍵のキャッシュ ---
    /** counter は後退させない。 */
    void upsert_credential(const CredentialInput& args);
    /** まとめて 1 トランザクションで取り込む。 */
    void upsert_credentials(const std::vector<CredentialInput>& rows);
    /** 取り込みと同じ 1 トランザクションで、rows に無い行を消す。戻りは消した件数。 */
    std::int64_t replace_credentials(const std::vector<CredentialInput>& rows);
    std::optional<CredentialRow> get_credential(const std::string& credential_id);
    std::vector<CredentialRow> list_credentials();
    std::int64_t count_credentials();
    /** この人の 1 件目の credential の roles 列 (JSON)。無ければ nullopt。 */
    std::optional<std::string> credential_roles_of(const std::string& user_id);
    void update_credential_counter(const std::string& credential_id, std::int64_t counter);

    /** `VACUUM INTO` で整合した断面を path へ書き出す (オンラインバックアップの代わり)。 */
    void backup_to(const std::filesystem::path& path);

    std::int64_t now() const { return now_(); }

private:
    Store(lapilli::sqlite::Database db, Clock now);
    lapilli::sqlite::Database db_;
    Clock now_;
    std::unique_ptr<std::mutex> mutex_;
};

} // namespace ostiarius::store
