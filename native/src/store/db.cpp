// Domain: credential-cache
#include "store/db.hpp"

#include <algorithm>
#include <chrono>
#include <iostream>
#include <set>

#include "lapilli/json.hpp"

namespace ostiarius::store {

namespace sq = lapilli::sqlite;

namespace {

const char* const kBaseSchema = R"SQL(
    CREATE TABLE IF NOT EXISTS credentials (
      user_id       TEXT NOT NULL,
      credential_id TEXT PRIMARY KEY,
      public_key    TEXT NOT NULL,
      counter       INTEGER NOT NULL DEFAULT 0,
      transports    TEXT NOT NULL DEFAULT '[]',
      synced_at     INTEGER NOT NULL
    );
    CREATE INDEX IF NOT EXISTS credentials_user ON credentials(user_id);
    CREATE TABLE IF NOT EXISTS verification_events (
      id           INTEGER PRIMARY KEY AUTOINCREMENT,
      at           INTEGER NOT NULL,
      kind         TEXT NOT NULL,
      method       TEXT,
      outcome      TEXT NOT NULL,
      subject_user TEXT,
      actor_user   TEXT,
      session_id   TEXT,
      top1_score   REAL,
      liveness     REAL,
      reason       TEXT,
      sent_at      INTEGER
    );
    CREATE INDEX IF NOT EXISTS verification_events_at ON verification_events(at);
    CREATE INDEX IF NOT EXISTS verification_events_staff_override_daily
      ON verification_events(kind, actor_user, at);
    CREATE TABLE IF NOT EXISTS outbox (
      id INTEGER PRIMARY KEY AUTOINCREMENT, target TEXT NOT NULL, payload TEXT NOT NULL,
      created_at INTEGER NOT NULL, attempts INTEGER NOT NULL DEFAULT 0, next_at INTEGER NOT NULL
    );
    CREATE INDEX IF NOT EXISTS outbox_next_at ON outbox(next_at);
  )SQL";

const char* const kFaceSchema = R"SQL(
    CREATE TABLE IF NOT EXISTS face_templates (
      user_id       TEXT PRIMARY KEY,
      facility_id   TEXT NOT NULL DEFAULT '',
      template_enc  BLOB NOT NULL,
      key_id        TEXT NOT NULL DEFAULT '',
      model_id      TEXT NOT NULL,
      quality       REAL NOT NULL DEFAULT 0,
      version       INTEGER NOT NULL,
      state         TEXT NOT NULL DEFAULT 'pending',
      consent_id    TEXT,
      enrolled_by   TEXT,
      enrolled_at   INTEGER NOT NULL,
      revoked_at    INTEGER,
      revoke_reason TEXT
    );
    CREATE INDEX IF NOT EXISTS face_templates_state ON face_templates(state);
    CREATE TABLE IF NOT EXISTS face_photos (
      user_id      TEXT PRIMARY KEY,
      facility_id  TEXT NOT NULL DEFAULT '',
      photo_enc    BLOB NOT NULL,
      key_id       TEXT NOT NULL,
      content_type TEXT NOT NULL DEFAULT 'image/jpeg',
      consent_id   TEXT,
      created_at   INTEGER NOT NULL
    );
    CREATE TABLE IF NOT EXISTS face_consents_copy (
      user_id        TEXT PRIMARY KEY,
      consent_id     TEXT NOT NULL,
      policy_version TEXT NOT NULL,
      at             INTEGER NOT NULL,
      revoked_at     INTEGER
    );
    CREATE TABLE IF NOT EXISTS sync_state (
      key        TEXT PRIMARY KEY,
      value      TEXT NOT NULL,
      updated_at INTEGER NOT NULL
    );
)SQL";

std::string json_strings(const std::vector<std::string>& values) {
    lapilli::Json array = lapilli::Json::array();
    for (const auto& value : values) array.push_back(value);
    return lapilli::json::stringify(array);
}

FaceTemplateRow read_template(const sq::Statement& r) {
    // SELECT * の列順 (スキーマの定義順)。
    return {r.column_text(0), r.column_text(1), r.column_blob(2), r.column_text(3), r.column_text(4),
            r.column_double(5), r.column_int64(6), r.column_text(7), r.column_optional<std::string>(8),
            r.column_optional<std::string>(9), r.column_int64(10), r.column_optional<std::int64_t>(11),
            r.column_optional<std::string>(12)};
}

FacePhotoRow read_photo(const sq::Statement& r) {
    return {r.column_text(0), r.column_text(1), r.column_blob(2), r.column_text(3), r.column_text(4),
            r.column_optional<std::string>(5), r.column_int64(6)};
}

FaceConsentCopyRow read_consent(const sq::Statement& r) {
    return {r.column_text(0), r.column_text(1), r.column_text(2), r.column_int64(3), r.column_optional<std::int64_t>(4)};
}

CredentialRow read_credential(const sq::Statement& r) {
    return {r.column_text(0), r.column_text(1), r.column_text(2), r.column_int64(3), r.column_text(4), r.column_int64(5),
            r.column_text(6)};
}

void write_credential(sq::Database& db, const CredentialInput& args, std::int64_t now) {
    db.prepare(R"SQL(INSERT INTO credentials
       (user_id, credential_id, public_key, counter, transports, synced_at, roles)
     VALUES (?, ?, ?, ?, ?, ?, ?)
     ON CONFLICT(credential_id) DO UPDATE SET
       user_id    = excluded.user_id,
       public_key = excluded.public_key,
       counter    = MAX(credentials.counter, excluded.counter),
       transports = excluded.transports,
       roles      = excluded.roles,
       synced_at  = excluded.synced_at)SQL")
        .bind_all(args.userId, args.credentialId, args.publicKey, args.counter, json_strings(args.transports), now,
                  json_strings(args.roles))
        .run();
}

std::int64_t count_of(sq::Statement& statement) {
    return statement.first([](const sq::Statement& r) { return r.column_int64(0); }).value_or(0);
}

// 同期キャッシュ時代の face_templates (state 列が無い) は、配布を止めた鍵で封緘されていて開けないので捨てる。
void migrate_legacy_face_templates(sq::Database& db) {
    const auto columns = db.table_columns("face_templates");
    if (columns.empty()) return;
    if (std::find(columns.begin(), columns.end(), "state") != columns.end()) return;
    auto count = db.prepare("SELECT COUNT(*) AS n FROM face_templates");
    const std::int64_t stale = count_of(count);
    db.exec("DROP TABLE face_templates");
    if (stale > 0) {
        std::cerr << "[ostiarius] 旧 Cernere 同期キャッシュの顔テンプレート " << stale
                  << " 件を破棄しました (封緘鍵がホスト内生成へ移行したため復号できません — kiosk で再登録してください)\n";
    }
}

} // namespace

std::int64_t system_now_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

std::string_view to_string(FaceTemplateState state) noexcept {
    switch (state) {
    case FaceTemplateState::pending: return "pending";
    case FaceTemplateState::active: return "active";
    case FaceTemplateState::revoked: return "revoked";
    }
    return "pending";
}

std::optional<FaceTemplateState> face_template_state_from(std::string_view text) noexcept {
    if (text == "pending") return FaceTemplateState::pending;
    if (text == "active") return FaceTemplateState::active;
    if (text == "revoked") return FaceTemplateState::revoked;
    return std::nullopt;
}

Store::Store(sq::Database db, Clock now) : db_(std::move(db)), now_(std::move(now)), mutex_(std::make_unique<std::mutex>()) {}
Store::Store(Store&&) noexcept = default;
Store& Store::operator=(Store&&) noexcept = default;
Store::~Store() = default;

Store Store::open(const std::filesystem::path& db_path, Clock now) {
    if (db_path.has_parent_path()) std::filesystem::create_directories(db_path.parent_path());
    sq::OpenOptions options;
    options.create = true;
    options.wal = true;
    const auto u8 = db_path.u8string();
    auto db = sq::Database::open(std::string(u8.begin(), u8.end()), options);
    db.exec(kBaseSchema);
    migrate_legacy_face_templates(db);
    db.exec(kFaceSchema);
    const auto columns = db.table_columns("credentials");
    if (std::find(columns.begin(), columns.end(), "roles") == columns.end()) {
        db.exec("ALTER TABLE credentials ADD COLUMN roles TEXT NOT NULL DEFAULT '[]'");
    }
    return Store(std::move(db), now ? std::move(now) : Clock(system_now_ms));
}

void Store::upsert_face_template(const FaceTemplateRecord& row) {
    std::lock_guard lock(*mutex_);
    db_.prepare(R"SQL(INSERT INTO face_templates
       (user_id, facility_id, template_enc, key_id, model_id, quality, version, state, consent_id, enrolled_by, enrolled_at, revoked_at, revoke_reason)
     VALUES (?,?,?,?,?,?,?,?,?,?,?,NULL,NULL)
     ON CONFLICT(user_id) DO UPDATE SET
       facility_id=excluded.facility_id, template_enc=excluded.template_enc, key_id=excluded.key_id,
       model_id=excluded.model_id, quality=excluded.quality, version=excluded.version, state=excluded.state,
       consent_id=excluded.consent_id, enrolled_by=excluded.enrolled_by, enrolled_at=excluded.enrolled_at,
       revoked_at=NULL, revoke_reason=NULL)SQL")
        .bind_all(row.userId, row.facilityId, row.templateEnc, row.keyId, row.modelId, row.quality, row.version,
                  to_string(row.state), row.consentId, row.enrolledBy, row.enrolledAt)
        .run();
}

std::optional<FaceTemplateRow> Store::get_face_template(const std::string& user_id) {
    std::lock_guard lock(*mutex_);
    auto statement = db_.prepare("SELECT * FROM face_templates WHERE user_id=?");
    statement.bind_all(user_id);
    return statement.first(read_template);
}

std::vector<FaceTemplateRow> Store::list_face_templates(std::optional<FaceTemplateState> state) {
    std::lock_guard lock(*mutex_);
    std::vector<FaceTemplateRow> rows;
    auto statement = state ? db_.prepare("SELECT * FROM face_templates WHERE state=? ORDER BY user_id")
                           : db_.prepare("SELECT * FROM face_templates ORDER BY user_id");
    if (state) statement.bind_all(to_string(*state));
    statement.for_each([&](const sq::Statement& r) { rows.push_back(read_template(r)); });
    return rows;
}

bool Store::set_face_template_state(const std::string& user_id, FaceTemplateState state, const StateChangeOptions& options) {
    std::lock_guard lock(*mutex_);
    const bool revoked = state == FaceTemplateState::revoked;
    const std::optional<std::int64_t> at = revoked ? std::optional<std::int64_t>(options.at.value_or(now_())) : std::nullopt;
    const std::optional<std::string> reason = revoked ? options.reason : std::nullopt;
    return db_.prepare("UPDATE face_templates SET state=?, revoked_at=?, revoke_reason=? WHERE user_id=?")
               .bind_all(to_string(state), at, reason, user_id)
               .run()
               .changes > 0;
}

void Store::delete_face_template(const std::string& user_id) {
    std::lock_guard lock(*mutex_);
    db_.prepare("DELETE FROM face_templates WHERE user_id=?").bind_all(user_id).run();
}

std::int64_t Store::count_face_templates(std::optional<FaceTemplateState> state) {
    std::lock_guard lock(*mutex_);
    auto statement = state ? db_.prepare("SELECT COUNT(*) AS n FROM face_templates WHERE state=?")
                           : db_.prepare("SELECT COUNT(*) AS n FROM face_templates");
    if (state) statement.bind_all(to_string(*state));
    return count_of(statement);
}

std::vector<std::string> Store::list_face_user_ids() {
    std::lock_guard lock(*mutex_);
    std::vector<std::string> ids;
    db_.prepare("SELECT user_id FROM face_templates ORDER BY user_id").for_each([&](const sq::Statement& r) {
        ids.push_back(r.column_text(0));
    });
    return ids;
}

void Store::upsert_face_photo(const FacePhotoRecord& row) {
    std::lock_guard lock(*mutex_);
    db_.prepare(R"SQL(INSERT INTO face_photos (user_id, facility_id, photo_enc, key_id, content_type, consent_id, created_at)
     VALUES (?,?,?,?,?,?,?)
     ON CONFLICT(user_id) DO UPDATE SET
       facility_id=excluded.facility_id, photo_enc=excluded.photo_enc, key_id=excluded.key_id,
       content_type=excluded.content_type, consent_id=excluded.consent_id, created_at=excluded.created_at)SQL")
        .bind_all(row.userId, row.facilityId, row.photoEnc, row.keyId, row.contentType, row.consentId, row.createdAt)
        .run();
}

std::optional<FacePhotoRow> Store::get_face_photo(const std::string& user_id) {
    std::lock_guard lock(*mutex_);
    auto statement = db_.prepare("SELECT * FROM face_photos WHERE user_id=?");
    statement.bind_all(user_id);
    return statement.first(read_photo);
}

void Store::delete_face_photo(const std::string& user_id) {
    std::lock_guard lock(*mutex_);
    db_.prepare("DELETE FROM face_photos WHERE user_id=?").bind_all(user_id).run();
}

std::vector<std::string> Store::list_face_photo_user_ids() {
    std::lock_guard lock(*mutex_);
    std::vector<std::string> ids;
    db_.prepare("SELECT user_id FROM face_photos ORDER BY user_id").for_each([&](const sq::Statement& r) {
        ids.push_back(r.column_text(0));
    });
    return ids;
}

void Store::upsert_face_consent_copy(const FaceConsentCopyRecord& row) {
    std::lock_guard lock(*mutex_);
    db_.prepare(R"SQL(INSERT INTO face_consents_copy (user_id, consent_id, policy_version, at, revoked_at)
     VALUES (?,?,?,?,?)
     ON CONFLICT(user_id) DO UPDATE SET
       consent_id=excluded.consent_id, policy_version=excluded.policy_version,
       at=excluded.at, revoked_at=excluded.revoked_at)SQL")
        .bind_all(row.userId, row.consentId, row.policyVersion, row.at, row.revokedAt)
        .run();
}

std::optional<FaceConsentCopyRow> Store::get_face_consent_copy(const std::string& user_id) {
    std::lock_guard lock(*mutex_);
    auto statement = db_.prepare("SELECT * FROM face_consents_copy WHERE user_id=?");
    statement.bind_all(user_id);
    return statement.first(read_consent);
}

std::vector<FaceConsentCopyRow> Store::list_face_consent_copies() {
    std::lock_guard lock(*mutex_);
    std::vector<FaceConsentCopyRow> rows;
    db_.prepare("SELECT * FROM face_consents_copy ORDER BY user_id").for_each([&](const sq::Statement& r) {
        rows.push_back(read_consent(r));
    });
    return rows;
}

FaceSubjectRowCounts Store::count_face_subject_rows(const std::string& user_id) {
    std::lock_guard lock(*mutex_);
    const auto count = [&](const char* sql) {
        auto statement = db_.prepare(sql);
        statement.bind_all(user_id);
        return count_of(statement);
    };
    return {count("SELECT COUNT(*) AS n FROM face_templates WHERE user_id=?"),
            count("SELECT COUNT(*) AS n FROM face_photos WHERE user_id=?"),
            count("SELECT COUNT(*) AS n FROM face_consents_copy WHERE user_id=?")};
}

FaceSubjectRowCounts Store::purge_face_subject(const std::string& user_id) {
    const auto before = count_face_subject_rows(user_id);
    std::lock_guard lock(*mutex_);
    // テンプレート・写真・同意の写しのどれかだけが残る状態を作らない (biometric-data-policy §3)。
    sq::Transaction tx(db_);
    db_.prepare("DELETE FROM face_templates WHERE user_id=?").bind_all(user_id).run();
    db_.prepare("DELETE FROM face_photos WHERE user_id=?").bind_all(user_id).run();
    db_.prepare("DELETE FROM face_consents_copy WHERE user_id=?").bind_all(user_id).run();
    tx.commit();
    return before;
}

std::optional<std::string> Store::get_sync_state(const std::string& key) {
    std::lock_guard lock(*mutex_);
    auto statement = db_.prepare("SELECT value FROM sync_state WHERE key=?");
    statement.bind_all(key);
    return statement.first([](const sq::Statement& r) { return r.column_text(0); });
}

void Store::set_sync_state(const std::string& key, const std::string& value) {
    std::lock_guard lock(*mutex_);
    db_.prepare(R"SQL(INSERT INTO sync_state (key, value, updated_at) VALUES (?,?,?)
     ON CONFLICT(key) DO UPDATE SET value=excluded.value, updated_at=excluded.updated_at)SQL")
        .bind_all(key, value, now_())
        .run();
}

void Store::record_face_event(const FaceEvent& event) {
    std::lock_guard lock(*mutex_);
    const std::string kind = event.kind.value_or("verify");
    // 1:N 照合の失敗行だけは subject を残さない (誰が弾かれたかの推測材料を作らない)。
    const bool anonymous_failure = kind == "verify" && event.outcome != "issued";
    const std::optional<std::string> subject = anonymous_failure ? std::nullopt : event.subjectUser;
    db_.prepare("INSERT INTO verification_events (at,kind,method,outcome,subject_user,actor_user,session_id,top1_score,liveness,reason) "
                "VALUES (?,?,?,?,?,?,?,?,?,?)")
        .bind_all(now_(), kind, event.method, event.outcome, subject, event.actorUser, event.sessionId, event.score,
                  event.liveness, event.reason)
        .run();
}

void Store::record_verification_issued(const std::string& method, const std::string& subject_user,
                                       const std::optional<std::string>& session_id) {
    std::lock_guard lock(*mutex_);
    db_.prepare(R"SQL(INSERT INTO verification_events (at, kind, method, outcome, subject_user, session_id)
     VALUES (?, 'verify', ?, 'issued', ?, ?))SQL")
        .bind_all(now_(), method, subject_user, session_id)
        .run();
}

std::int64_t Store::count_staff_overrides_since(const std::string& actor_user, std::int64_t since) {
    std::lock_guard lock(*mutex_);
    auto statement = db_.prepare("SELECT COUNT(*) AS n FROM verification_events WHERE kind = ? AND actor_user = ? AND at >= ?");
    statement.bind_all(std::string("staff_override"), actor_user, since);
    return count_of(statement);
}

void Store::rotate_face_events(double retention_days) {
    std::lock_guard lock(*mutex_);
    const double cutoff = static_cast<double>(now_()) - retention_days * 86'400'000.0;
    db_.prepare("DELETE FROM verification_events WHERE at < ?").bind_all(cutoff).run();
}

std::vector<VerificationEventRow> Store::list_verification_events() {
    std::lock_guard lock(*mutex_);
    std::vector<VerificationEventRow> rows;
    db_.prepare("SELECT id,at,kind,method,outcome,subject_user,actor_user,session_id,top1_score,liveness,reason,sent_at "
                "FROM verification_events ORDER BY id")
        .for_each([&](const sq::Statement& r) {
            rows.push_back({r.column_int64(0), r.column_int64(1), r.column_text(2), r.column_optional<std::string>(3),
                            r.column_text(4), r.column_optional<std::string>(5), r.column_optional<std::string>(6),
                            r.column_optional<std::string>(7), r.column_optional<double>(8), r.column_optional<double>(9),
                            r.column_optional<std::string>(10), r.column_optional<std::int64_t>(11)});
        });
    return rows;
}

void Store::enqueue_outbox(const std::string& target, const std::string& payload) {
    std::lock_guard lock(*mutex_);
    const std::int64_t now = now_();
    db_.prepare("INSERT INTO outbox (target,payload,created_at,next_at) VALUES (?,?,?,?)").bind_all(target, payload, now, now).run();
}

std::vector<OutboxRow> Store::list_due_outbox(std::optional<std::int64_t> now) {
    std::lock_guard lock(*mutex_);
    std::vector<OutboxRow> rows;
    auto statement = db_.prepare("SELECT id,target,payload,attempts,next_at FROM outbox WHERE next_at<=? ORDER BY id");
    statement.bind_all(now.value_or(now_()));
    statement.for_each([&](const sq::Statement& r) {
        rows.push_back({r.column_int64(0), r.column_text(1), r.column_text(2), r.column_int64(3), r.column_int64(4)});
    });
    return rows;
}

void Store::acknowledge_outbox(std::int64_t id) {
    std::lock_guard lock(*mutex_);
    db_.prepare("DELETE FROM outbox WHERE id=?").bind_all(id).run();
}

void Store::defer_outbox(const OutboxRow& row) {
    std::lock_guard lock(*mutex_);
    const std::int64_t attempts = row.attempts + 1;
    // Math.min(30_000 * 2 ** attempts, 900_000)
    const std::int64_t delay = attempts >= 5 ? 900'000 : std::min<std::int64_t>(30'000LL << attempts, 900'000);
    db_.prepare("UPDATE outbox SET attempts=?,next_at=? WHERE id=?").bind_all(attempts, now_() + delay, row.id).run();
}

std::int64_t Store::count_outbox() {
    std::lock_guard lock(*mutex_);
    auto statement = db_.prepare("SELECT COUNT(*) AS n FROM outbox");
    return count_of(statement);
}

void Store::upsert_credential(const CredentialInput& args) {
    std::lock_guard lock(*mutex_);
    write_credential(db_, args, now_());
}

void Store::upsert_credentials(const std::vector<CredentialInput>& rows) {
    std::lock_guard lock(*mutex_);
    sq::Transaction tx(db_);
    for (const auto& row : rows) write_credential(db_, row, now_());
    tx.commit();
}

std::int64_t Store::replace_credentials(const std::vector<CredentialInput>& rows) {
    std::lock_guard lock(*mutex_);
    std::set<std::string> kept;
    for (const auto& row : rows) kept.insert(row.credentialId);
    sq::Transaction tx(db_);
    std::vector<std::string> gone;
    db_.prepare("SELECT credential_id FROM credentials").for_each([&](const sq::Statement& r) {
        if (auto id = r.column_text(0); !kept.contains(id)) gone.push_back(std::move(id));
    });
    for (const auto& id : gone) db_.prepare("DELETE FROM credentials WHERE credential_id = ?").bind_all(id).run();
    for (const auto& row : rows) write_credential(db_, row, now_());
    tx.commit();
    return static_cast<std::int64_t>(gone.size());
}

std::optional<CredentialRow> Store::get_credential(const std::string& credential_id) {
    std::lock_guard lock(*mutex_);
    auto statement = db_.prepare("SELECT * FROM credentials WHERE credential_id = ?");
    statement.bind_all(credential_id);
    return statement.first(read_credential);
}

std::vector<CredentialRow> Store::list_credentials() {
    std::lock_guard lock(*mutex_);
    std::vector<CredentialRow> rows;
    db_.prepare("SELECT * FROM credentials ORDER BY synced_at DESC").for_each([&](const sq::Statement& r) {
        rows.push_back(read_credential(r));
    });
    return rows;
}

std::int64_t Store::count_credentials() {
    std::lock_guard lock(*mutex_);
    auto statement = db_.prepare("SELECT COUNT(*) AS n FROM credentials");
    return count_of(statement);
}

std::optional<std::string> Store::credential_roles_of(const std::string& user_id) {
    std::lock_guard lock(*mutex_);
    auto statement = db_.prepare("SELECT roles FROM credentials WHERE user_id=? LIMIT 1");
    statement.bind_all(user_id);
    return statement.first([](const sq::Statement& r) { return r.column_text(0); });
}

void Store::update_credential_counter(const std::string& credential_id, std::int64_t counter) {
    std::lock_guard lock(*mutex_);
    db_.prepare("UPDATE credentials SET counter = ? WHERE credential_id = ?").bind_all(counter, credential_id).run();
}

void Store::backup_to(const std::filesystem::path& path) {
    std::lock_guard lock(*mutex_);
    const auto u8 = path.u8string();
    db_.prepare("VACUUM INTO ?").bind_all(std::string(u8.begin(), u8.end())).run();
}

} // namespace ostiarius::store
