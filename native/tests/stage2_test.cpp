// Domain: face-verification
// 段2の物差し: 顔データの正本 (SQLite・鍵ファイル・封緘・roster・失効・バックアップ) の往復。
//
// scripts/native/stage2-roundtrip.ts と同じシナリオ・同じ正規形 dump をここでも持ち、
//   1. Node が書いた DB と鍵ファイル (fixtures/stage2/node) を C++ が読んで expected-dump.json と一致する
//   2. C++ が書いた DB と鍵ファイルを C++ が読んで expected-dump.json と一致する
// を確かめる。C++ が書いたものを Node が読めることは、環境変数 OSTIARIUS_STAGE2_OUT に出力先を
// 渡してこのテストを走らせ、`stage2-roundtrip.ts dump` で同じ JSON になることを CI で確かめる。
#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <regex>
#include <set>
#include <string>
#include <vector>

#include "config/env.hpp"
#include "face/backup.hpp"
#include "face/local_key.hpp"
#include "face/local_store.hpp"
#include "lapilli/crypto.hpp"
#include "lapilli/fs.hpp"
#include "lapilli/json.hpp"
#include "lapilli/sqlite.hpp"
#include "lapilli/test/check.hpp"
#include "store/db.hpp"

namespace fs = std::filesystem;
namespace face = ostiarius::face;
namespace store = ostiarius::store;
using lapilli::Json;

namespace {

constexpr std::int64_t kT0 = 1797235200000;  // 2026-12-14T08:00:00Z
constexpr std::int64_t kDay = 86'400'000;
const std::string kModel = "arcface-r100";
const fs::path kFixtureDir = fs::path(OSTIARIUS_NATIVE_FIXTURES) / "stage2";
const std::set<std::string> kFixedKeyIds = {"tpl-old", "tpl-cur"};

std::int64_t g_now = kT0;
std::int64_t clock_now() { return g_now; }

std::vector<float> embedding(int seed) {
    std::vector<float> out(512);
    for (int i = 0; i < 512; ++i) out[static_cast<std::size_t>(i)] = static_cast<float>(((i * 37 + seed * 11) % 101) - 50) / 64.0f;
    return out;
}

store::Bytes bytes(std::size_t length, std::size_t step) {
    store::Bytes out(length);
    for (std::size_t i = 0; i < length; ++i) out[i] = static_cast<std::uint8_t>((i * step) & 0xff);
    return out;
}

std::string_view view(const store::Bytes& value) {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): バイト列を char の列として読む (§C2.5)
    return {reinterpret_cast<const char*>(value.data()), value.size()};
}
std::string sha256(std::string_view data) { return lapilli::crypto::sha256_hex(data); }
std::string float_bytes(const std::vector<float>& value) {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): float の並びをそのままのバイト列で比べる (§C2.5)
    return std::string(reinterpret_cast<const char*>(value.data()), value.size() * sizeof(float));
}

std::string utf8(const fs::path& path) {
    const auto u8 = path.u8string();
    return std::string(u8.begin(), u8.end());
}


fs::path fresh_dir(const std::string& name) {
    const auto dir = fs::temp_directory_path() / ("ostiarius-stage2-" + name + "-" + lapilli::crypto::random_hex(6));
    fs::create_directories(dir);
    return dir;
}

// --- シナリオ (stage2-roundtrip.ts の writeScenario と同じ手順) ------------------------------------

const Json& revocations_body() {
    static const Json value = Json::parse(R"({"revocations":[
        {"userId":"u5","facilityId":"fac-1","reason":"withdrawn","at":1797235200000},
        {"userId":"ghost"},{"nope":1},"junk"]})");
    return value;
}

const Json& consents_body() {
    static const Json value = Json::parse(R"({"consents":[
        {"userId":"u6","consentId":"c-u6","policyVersion":"face-local-v2","at":1797235200000,"revokedAt":1797235200001},
        {"userId":"u2","consentId":"c-u2","at":1797235198000},
        {"userId":"u1","consentId":"c-u1","policyVersion":"face-local-v2","at":1797235199000,"revokedAt":0},
        {"userId":"","consentId":"c-x"},{"userId":"u7"}]})");
    return value;
}

void write_scenario(const fs::path& dir) {
    fs::create_directories(dir);
    fs::copy_file(kFixtureDir / "keys-initial.json", dir / face::kFaceKeyFileName, fs::copy_options::overwrite_existing);

    g_now = kT0 - 10 * kDay;
    auto db = store::Store::open(dir / "ostiarius.db", clock_now);
    db.record_face_event({.outcome = "issued", .method = "face", .subjectUser = "old-user"});

    g_now = kT0;
    const auto keys = face::load_local_face_keys(dir, g_now);
    face::store_face_template(db, keys, {.userId = "u1", .facilityId = "fac-1", .embedding = embedding(1), .modelId = kModel,
                                         .quality = 0.875, .state = store::FaceTemplateState::active, .consentId = "c-u1",
                                         .enrolledBy = "staff-1"});
    face::store_face_consent_copy(db, {.userId = "u1", .consentId = "c-u1", .policyVersion = "face-local-v2", .at = kT0 - 1000});
    face::store_face_photo(db, keys, {.userId = "u1", .facilityId = "fac-1", .bytes = bytes(300, 7), .contentType = "image/jpeg",
                                      .consentId = "c-u1"});

    g_now = kT0 + 1000;
    face::store_face_template(db, keys, {.userId = "u2", .facilityId = "fac-1", .embedding = embedding(2), .modelId = kModel,
                                         .quality = 0.5, .state = store::FaceTemplateState::pending, .version = 5,
                                         .enrolledAt = kT0 - 5000});
    face::store_face_photo(db, keys, {.userId = "u2", .facilityId = "fac-1", .bytes = bytes(64, 13), .contentType = "image/png",
                                      .createdAt = kT0 - 6000});
    face::activate_face_template(db, "u2");
    face::activate_face_template(db, "nobody");

    const auto* old = keys.by_id("tpl-old");
    LAPILLI_CHECK(old != nullptr);
    const auto plain = float_bytes(embedding(3));
    db.upsert_face_template({.userId = "u3", .facilityId = "fac-2",
                             .templateEnc = face::seal_face_value(*old, store::Bytes(plain.begin(), plain.end())),
                             .keyId = "tpl-old", .modelId = kModel, .quality = 0.25, .version = 7,
                             .state = store::FaceTemplateState::active, .consentId = "c-u3", .enrolledAt = kT0 - 10});
    face::store_face_consent_copy(db, {.userId = "u3", .consentId = "c-u3", .policyVersion = "face-local-v2", .at = kT0 - 400 * kDay});

    face::store_face_template(db, keys, {.userId = "u4", .facilityId = "fac-1", .embedding = embedding(4), .modelId = "other-model",
                                         .quality = 1, .state = store::FaceTemplateState::active});
    face::store_face_template(db, keys, {.userId = "u5", .facilityId = "fac-1", .embedding = embedding(5), .modelId = kModel,
                                         .quality = 1, .state = store::FaceTemplateState::active});
    face::store_face_photo(db, keys, {.userId = "u5", .facilityId = "fac-1", .bytes = bytes(10, 3), .contentType = "image/jpeg"});
    face::store_face_template(db, keys, {.userId = "u6", .facilityId = "fac-1", .embedding = embedding(6), .modelId = kModel,
                                         .quality = 1, .state = store::FaceTemplateState::active});
    face::store_face_consent_copy(db, {.userId = "u6", .consentId = "c-u6", .policyVersion = "face-local-v2", .at = kT0});

    // pullFaceRevocations / pullFaceConsents の適用部分 (HTTP は段5)。
    std::vector<face::FaceRevocation> revocations;
    for (const auto& item : revocations_body().at("revocations")) {
        if (auto revocation = face::to_face_revocation(item, g_now)) revocations.push_back(*revocation);
    }
    LAPILLI_CHECK_EQ(face::apply_face_revocations(db, revocations), std::int64_t{1});
    db.set_sync_state(std::string(face::kRevocationSinceKey), std::to_string(g_now - face::kRevocationSinceOverlapMs));
    std::vector<store::FaceConsentCopyRecord> consents;
    for (const auto& item : consents_body().at("consents")) {
        if (auto consent = face::to_face_consent(item, g_now)) consents.push_back(*consent);
    }
    LAPILLI_CHECK_EQ(face::apply_face_consents(db, consents), std::int64_t{3});

    g_now = kT0 + 2000;
    face::store_face_template(db, keys, {.userId = "u1", .facilityId = "fac-1", .embedding = embedding(11), .modelId = kModel,
                                         .quality = 0.9375, .state = store::FaceTemplateState::active, .consentId = "c-u1",
                                         .enrolledBy = "staff-2"});

    db.record_face_event({.outcome = "issued", .method = "face", .subjectUser = "u1", .sessionId = "s-0", .score = 0.91, .liveness = 0.8});
    db.record_face_event({.outcome = "rejected", .method = "face", .subjectUser = "u2", .score = 0.3, .reason = "low_score"});
    db.record_face_event({.outcome = "issued", .subjectUser = "u2", .actorUser = "staff-1", .reason = "manual", .kind = "staff_override"});
    db.record_face_event({.outcome = "stored", .subjectUser = "u1", .actorUser = "staff-1", .kind = "enroll"});
    db.record_verification_issued("passkey", "u9", std::string("s-1"));
    db.record_verification_issued("password", "u8", std::nullopt);

    g_now = kT0 + 3000;
    db.enqueue_outbox("aedilis", R"({"a":1})");
    db.enqueue_outbox("cernere", "{\"b\":\"ユーザー\"}");
    db.enqueue_outbox("cernere", R"({"c":3})");
    const auto due = db.list_due_outbox(g_now);
    LAPILLI_CHECK_EQ(due.size(), std::size_t{3});
    db.defer_outbox(due[0]);
    auto nine = due[0];
    nine.attempts = 9;
    db.defer_outbox(nine);
    db.acknowledge_outbox(due[1].id);

    db.upsert_credential({.userId = "u1", .credentialId = "cred-a", .publicKey = "pk-a", .counter = 5, .transports = {"usb", "nfc"},
                          .roles = {"student"}});
    g_now = kT0 + 4000;
    db.upsert_credential({.userId = "u1", .credentialId = "cred-a", .publicKey = "pk-a2", .counter = 3, .transports = {"internal"}});
    g_now = kT0 + 4500;
    db.upsert_credential({.userId = "u2", .credentialId = "cred-b", .publicKey = "pk-b", .counter = 0, .transports = {},
                          .roles = {"staff", "ad\"min\\"}});
    db.update_credential_counter("cred-b", 9);
    db.set_sync_state("custom", "x");

    g_now = kT0 + 5000;
    db.rotate_face_events(7);

    const face::FaceBackupOptions refused{.backupDir = dir, .dataDir = dir, .generations = 1};
    const auto refusal = face::run_face_backup(db, refused, g_now);
    LAPILLI_CHECK(!refusal.ok);
    LAPILLI_CHECK(refusal.reason == std::optional<std::string>("backup_dir_equals_data_dir"));
    const face::FaceBackupOptions options{.backupDir = dir / "backup", .dataDir = dir, .generations = 1};
    const auto first = face::run_face_backup(db, options, kT0 + 5000);
    LAPILLI_CHECK(first.ok);
    LAPILLI_CHECK_EQ(first.rotated, std::int64_t{0});
    const auto second = face::run_face_backup(db, options, kT0 + 86'400'123);
    LAPILLI_CHECK(second.ok);
    LAPILLI_CHECK_EQ(second.rotated, std::int64_t{1});
    LAPILLI_CHECK_EQ(utf8(second.path.filename()), std::string("ostiarius-20261215T080000Z.db"));
}

// --- 正規形 dump (stage2-roundtrip.ts の dump と同じ形) ---------------------------------------------

/** 生成鍵の ID は乱数なので形だけ確かめて置き換える。 */
std::string normalize_key_id(const std::string& key_id) {
    if (kFixedKeyIds.contains(key_id)) return key_id;
    std::smatch match;
    if (std::regex_match(key_id, match, std::regex("^(tpl|pho)-[0-9a-f]{16}$"))) return match[1].str() + "-<generated>";
    return "<bad " + key_id + ">";
}

Json typed_tables(lapilli::sqlite::Database& db) {
    std::vector<std::string> names;
    db.prepare("SELECT name FROM sqlite_master WHERE type='table' ORDER BY name").for_each([&](const auto& row) {
        names.push_back(row.column_text(0));
    });
    Json out = Json::object();
    for (const auto& name : names) {
        const auto columns = db.table_columns(name);
        std::string select;
        for (const auto& column : columns) {
            if (!select.empty()) select += ", ";
            select += "typeof(\"" + column + "\"), \"" + column + "\"";
        }
        Json rows = Json::array();
        db.prepare("SELECT " + select + " FROM \"" + name + "\" ORDER BY rowid").for_each([&](const auto& row) {
            Json record = Json::object();
            for (std::size_t i = 0; i < columns.size(); ++i) {
                const int at = static_cast<int>(i * 2);
                const auto type = row.column_text(at);
                Json value;
                if (type == "integer") value = row.column_int64(at + 1);
                else if (type == "real") value = row.column_double(at + 1);
                else if (type == "text") value = columns[i] == "key_id" ? normalize_key_id(row.column_text(at + 1)) : row.column_text(at + 1);
                else if (type == "blob") value = static_cast<std::int64_t>(row.column_blob(at + 1).size());
                else value = nullptr;
                record[columns[i]] = Json::array({type, value});
            }
            rows.push_back(std::move(record));
        });
        out[name] = std::move(rows);
    }
    return out;
}

Json normalize_key_file(const std::string& text) {
    Json file = lapilli::json::parse(text);
    Json keys = Json::array();
    if (file.contains("keys")) {
        for (auto entry : file.at("keys")) {
            const auto key_id = entry.value("keyId", std::string());
            if (!kFixedKeyIds.contains(key_id)) {
                const std::string prefix = entry.value("purpose", std::string()) == "template" ? "tpl" : "pho";
                const auto key_text = entry.value("key", std::string());
                const auto key = lapilli::crypto::base64_decode(key_text);
                entry["keyId"] = std::regex_match(key_id, std::regex("^" + prefix + "-[0-9a-f]{16}$")) ? prefix + "-<generated>"
                                                                                                      : "<bad " + key_id + ">";
                entry["key"] = key && key->size() == 32 ? std::string("<generated 32 bytes>") : "<bad " + key_text + ">";
            }
            keys.push_back(std::move(entry));
        }
    }
    file["keys"] = std::move(keys);
    return file;
}

std::string generated_key_id(const face::LocalFaceKeys& keys, const std::string& key_id) {
    if (kFixedKeyIds.contains(key_id)) return key_id;
    const auto* key = keys.by_id(key_id);
    if (!key) return "<unknown " + key_id + ">";
    return key->purpose == face::FaceKeyPurpose::template_ ? "tpl-<generated>" : "pho-<generated>";
}

Json optional_json(const std::optional<std::string>& value) { return value ? Json(*value) : Json(nullptr); }

Json counts_json(const store::FaceSubjectRowCounts& counts) {
    return {{"templates", counts.templates}, {"photos", counts.photos}, {"consents", counts.consents}};
}

Json dump(const fs::path& dir) {
    const auto key_text = lapilli::fs::read_file_or_throw(dir / face::kFaceKeyFileName, 1 << 20);
    const auto keys = face::load_local_face_keys(dir, kT0);
    auto db = store::Store::open(dir / "ostiarius.db", clock_now);
    auto raw = lapilli::sqlite::Database::open(utf8(dir / "ostiarius.db"));

    Json schema = Json::array();
    raw.prepare("SELECT type, name, tbl_name, sql FROM sqlite_master ORDER BY name").for_each([&](const auto& row) {
        schema.push_back({{"type", row.column_text(0)},
                          {"name", row.column_text(1)},
                          {"tbl_name", row.column_text(2)},
                          {"sql", optional_json(row.template column_optional<std::string>(3))}});
    });

    Json templates = Json::array();
    for (const auto& user_id : db.list_face_user_ids()) {
        const auto read = face::read_face_template(db, keys, user_id);
        if (!read) {
            templates.push_back({{"userId", user_id}, {"readable", false}});
            continue;
        }
        templates.push_back({{"userId", user_id},
                             {"keyId", generated_key_id(keys, read->row.key_id)},
                             {"state", read->row.state},
                             {"version", read->row.version},
                             {"embeddingSha256", sha256(float_bytes(read->embedding))}});
    }
    Json photos = Json::array();
    for (const auto& user_id : db.list_face_photo_user_ids()) {
        const auto photo = face::read_face_photo(db, keys, user_id);
        if (!photo) {
            photos.push_back({{"userId", user_id}, {"readable", false}});
            continue;
        }
        photos.push_back({{"userId", user_id},
                          {"contentType", photo->contentType},
                          {"createdAt", photo->createdAt},
                          {"sha256", sha256(view(photo->bytes))}});
    }
    const auto roster = face::build_face_roster(db, keys, kModel, kT0 + 5000);
    Json roster_embeddings = Json::array();
    for (const auto& value : roster.embeddings) roster_embeddings.push_back(sha256(float_bytes(value)));
    auto probe = embedding(11);
    probe[0] += 0.5f;
    const auto match = face::find_face_match(probe, roster);

    Json credentials = Json::array();
    for (const auto& row : db.list_credentials()) {
        credentials.push_back({{"user_id", row.user_id},
                               {"credential_id", row.credential_id},
                               {"public_key", row.public_key},
                               {"counter", row.counter},
                               {"transports", row.transports},
                               {"synced_at", row.synced_at},
                               {"roles", row.roles}});
    }
    Json outbox = Json::array();
    for (const auto& row : db.list_due_outbox(kT0 + kDay)) {
        outbox.push_back({{"id", row.id}, {"target", row.target}, {"payload", row.payload}, {"attempts", row.attempts}, {"next_at", row.next_at}});
    }

    Json backups = Json::array();
    std::vector<std::string> names;
    for (const auto& entry : fs::directory_iterator(dir / "backup")) names.push_back(utf8(entry.path().filename()));
    std::sort(names.begin(), names.end());
    for (const auto& name : names) {
        auto copy = lapilli::sqlite::Database::open(utf8(dir / "backup" / name));
        backups.push_back({{"name", name}, {"tables", typed_tables(copy)}});
    }

    Json out = Json::object();
    out["keyFile"] = normalize_key_file(key_text);
    out["currentKeys"] = {{"template", generated_key_id(keys, keys.template_key().keyId)},
                          {"photo", generated_key_id(keys, keys.photo_key().keyId)}};
    out["schema"] = std::move(schema);
    out["tables"] = typed_tables(raw);
    Json api = Json::object();
    api["templates"] = std::move(templates);
    api["photos"] = std::move(photos);
    api["roster"] = {{"userIds", roster.userIds}, {"embeddings", std::move(roster_embeddings)}};
    api["match"] = match ? Json{{"userId", match->userId}, {"score", match->score}, {"runnerUp", match->runnerUp}} : Json(nullptr);
    api["revocationSince"] = face::revocation_since(db, face::kRevocationLookbackMs, kT0 + 5000);
    api["revocationSinceDefault"] = optional_json(db.get_sync_state("missing"));
    api["customState"] = optional_json(db.get_sync_state("custom"));
    api["credentials"] = std::move(credentials);
    api["dueOutbox"] = std::move(outbox);
    api["staffOverrides"] = db.count_staff_overrides_since("staff-1", kT0);
    api["u2Rows"] = counts_json(db.count_face_subject_rows("u2"));
    api["u5Rows"] = counts_json(db.count_face_subject_rows("u5"));
    out["api"] = std::move(api);
    out["backups"] = std::move(backups);
    return out;
}

void check_dump(const fs::path& dir, const std::string& label) {
    auto expected = lapilli::fs::read_file_or_throw(kFixtureDir / "expected-dump.json", 16 << 20);
    // Windows の checkout (core.autocrlf) では fixture が CRLF になる。
    std::erase(expected, '\r');
    const auto actual = lapilli::json::stringify(dump(dir), 2) + "\n";
    if (actual != expected) {
        const auto path = fs::temp_directory_path() / ("ostiarius-stage2-" + label + "-actual.json");
        lapilli::fs::write_file(path, actual);
        std::cerr << "stage2 dump mismatch (" << label << "): diff " << utf8(kFixtureDir / "expected-dump.json") << " " << utf8(path) << "\n";
    }
    LAPILLI_CHECK(actual == expected);
}

} // namespace

LAPILLI_TEST("C++ reads the DB and key file Node wrote") {
    const auto dir = fresh_dir("node");
    fs::copy(kFixtureDir / "node", dir, fs::copy_options::recursive | fs::copy_options::overwrite_existing);
    check_dump(dir, "node");
    std::error_code ignored;
    fs::remove_all(dir, ignored);
}

LAPILLI_TEST("C++ writes the same scenario Node does") {
    // 環境変数は config::process_env で読む (MSVC は std::getenv を C4996 で止める)。
    const auto out = ostiarius::config::process_env()("OSTIARIUS_STAGE2_OUT");
    const bool keep = out && !out->empty();
    const auto dir = keep ? fs::path(std::u8string(out->begin(), out->end())) : fresh_dir("cpp");
    if (keep) fs::remove_all(dir);
    write_scenario(dir);
    check_dump(dir, "cpp");
    if (!keep) {
        std::error_code ignored;
        fs::remove_all(dir, ignored);
    }
}
