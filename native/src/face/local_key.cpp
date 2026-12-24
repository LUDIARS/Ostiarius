// Domain: face-verification
#include "face/local_key.hpp"

#include <cstring>
#include <fstream>
#include <iostream>
#include <memory>

#include <openssl/evp.h>

#include "crypto/openssl_bytes.hpp"
#include "lapilli/crypto.hpp"
#include "lapilli/fs.hpp"
#include "lapilli/json.hpp"
#include "contracts/contract_runtime.hpp" /* augur-inject:import:c52cb239 */
#include "../contracts/load_local_face_keys.hpp" /* augur-inject:contract-predicate:ef6cd5ca */

namespace ostiarius::face {

namespace {

constexpr std::size_t kKeyBytes = 32;
constexpr std::size_t kNonceBytes = 12;
constexpr std::size_t kTagBytes = 16;
constexpr std::size_t kMaxKeyFileBytes = 1 << 20;

static_assert(sizeof(float) == 4, "float32 required");

struct StoredKey {
    std::string keyId;
    FaceKeyPurpose purpose;
    std::string key;  // base64
    lapilli::Json createdAt;  // Node 版は型を検査しない。比較は数値どうしだけ (下の newer)
    /** 書き戻す形。Node 版は読んだ object をそのまま JSON.stringify するので、鍵順も余分な項目も残す。 */
    lapilli::Json raw;
};

std::string_view purpose_name(FaceKeyPurpose purpose) { return purpose == FaceKeyPurpose::template_ ? "template" : "photo"; }

std::string path_text(const std::filesystem::path& path) {
    const auto u8 = path.u8string();
    return std::string(u8.begin(), u8.end());
}

std::vector<StoredKey> read_key_file(const std::filesystem::path& path) {
    lapilli::Json parsed;
    try {
        parsed = lapilli::json::parse(lapilli::fs::read_file_or_throw(path, kMaxKeyFileBytes));
    } catch (...) {
        // 生成し直すと既存の登録が全部開けなくなる。壊れた鍵ファイルは運用者に直させる。
        throw FaceKeyError("[ostiarius] 顔鍵ファイルを読めません: " + path_text(path) + " (復旧できない場合は全員の再登録が必要です)");
    }
    std::vector<StoredKey> keys;
    if (!parsed.is_object()) return keys;
    const auto list = parsed.find("keys");
    if (list == parsed.end() || !list->is_array()) return keys;
    for (const auto& entry : *list) {
        // isStoredKey: keyId と key が文字列、purpose が template / photo。
        if (!entry.is_object()) continue;
        const auto id = entry.find("keyId");
        const auto key = entry.find("key");
        const auto purpose = entry.find("purpose");
        if (id == entry.end() || !id->is_string() || key == entry.end() || !key->is_string()) continue;
        if (purpose == entry.end() || !purpose->is_string()) continue;
        const auto name = purpose->get<std::string>();
        if (name != "template" && name != "photo") continue;
        const auto created = entry.find("createdAt");
        keys.push_back({id->get<std::string>(), name == "template" ? FaceKeyPurpose::template_ : FaceKeyPurpose::photo,
                        key->get<std::string>(), created == entry.end() ? lapilli::Json() : *created, entry});
    }
    return keys;
}

void write_key_file(const std::filesystem::path& path, const std::vector<StoredKey>& keys) {
    lapilli::Json file;
    file["version"] = 1;
    file["keys"] = lapilli::Json::array();
    for (const auto& stored : keys) file["keys"].push_back(stored.raw);
    const std::string text = lapilli::json::stringify(file, 2) + "\n";
    {
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        if (!out) throw FaceKeyError("[ostiarius] 顔鍵ファイルを書けません: " + path_text(path));
        out.write(text.data(), static_cast<std::streamsize>(text.size()));
        if (!out) throw FaceKeyError("[ostiarius] 顔鍵ファイルを書けません: " + path_text(path));
    }
    std::error_code ignored;  // Windows では実質効かない。ディスク暗号化が前提 (README)
    std::filesystem::permissions(path, std::filesystem::perms::owner_read | std::filesystem::perms::owner_write,
                                 std::filesystem::perm_options::replace, ignored);
}

StoredKey generate_key(FaceKeyPurpose purpose, std::int64_t now) {
    StoredKey stored{std::string(purpose == FaceKeyPurpose::template_ ? "tpl-" : "pho-") + lapilli::crypto::random_hex(8), purpose,
                     lapilli::crypto::base64_encode(lapilli::crypto::random_bytes(kKeyBytes)), lapilli::Json(now), {}};
    stored.raw["keyId"] = stored.keyId;
    stored.raw["purpose"] = std::string(purpose_name(purpose));
    stored.raw["key"] = stored.key;
    stored.raw["createdAt"] = now;
    return stored;
}

FaceKey to_face_key(const StoredKey& stored) {
    const auto decoded = lapilli::crypto::base64_decode(stored.key);
    if (!decoded || decoded->size() != kKeyBytes) {
        throw FaceKeyError("[ostiarius] 顔鍵 " + stored.keyId + " が 32 byte ではありません");
    }
    return {stored.keyId, Bytes(decoded->begin(), decoded->end()), stored.purpose};
}

// key.createdAt > latest.createdAt (数値どうしでなければ false。undefined との比較と同じ)。
bool newer(const lapilli::Json& a, const lapilli::Json& b) {
    return a.is_number() && b.is_number() && a.get<double>() > b.get<double>();
}

const StoredKey* current_of(const std::vector<StoredKey>& keys, FaceKeyPurpose purpose) {
    const StoredKey* latest = nullptr;
    for (const auto& key : keys) {
        if (key.purpose != purpose) continue;
        if (!latest || newer(key.createdAt, latest->createdAt)) latest = &key;
    }
    return latest;
}

struct CipherCtx {
    EVP_CIPHER_CTX* ctx = EVP_CIPHER_CTX_new();
    ~CipherCtx() { EVP_CIPHER_CTX_free(ctx); }
};

} // namespace

LocalFaceKeys::LocalFaceKeys(FaceKey template_key, FaceKey photo_key, std::map<std::string, FaceKey> by_id)
    : template_(std::move(template_key)), photo_(std::move(photo_key)), by_id_(by_id.begin(), by_id.end()) {}

const FaceKey* LocalFaceKeys::by_id(std::string_view key_id) const {
    const auto it = by_id_.find(key_id);
    return it == by_id_.end() ? nullptr : &it->second;
}

LocalFaceKeys load_local_face_keys(const std::filesystem::path& data_dir, std::int64_t now) { return ::augur::invoke_observed(::augur::ContractSpec{"C-1", "155e2466", "src/face/local_key.cpp:136"}, ostiarius::contracts::load_local_face_keys_checks, [&]() -> LocalFaceKeys { /* augur-inject:contract-wrap:155e2466 */
    const auto path = data_dir / std::filesystem::path(std::string(kFaceKeyFileName));
    std::filesystem::create_directories(data_dir);
    auto keys = std::filesystem::exists(path) ? read_key_file(path) : std::vector<StoredKey>{};
    std::vector<std::string> generated;
    for (const auto purpose : {FaceKeyPurpose::template_, FaceKeyPurpose::photo}) {
        if (current_of(keys, purpose)) continue;
        keys.push_back(generate_key(purpose, now));
        generated.emplace_back(purpose_name(purpose));
    }
    if (!generated.empty()) {
        write_key_file(path, keys);
        std::cout << "[ostiarius] 顔データの封緘鍵をホスト内で生成しました (" << (generated.size() == 2 ? "template, photo" : generated[0])
                  << ") — ホスト外へ配布しません\n";
    }
    // Node 版の new Map(...) と同じく、同じ鍵 ID は後ろの鍵が勝つ。全鍵を先に検査する。
    std::map<std::string, FaceKey> by_id;
    for (const auto& stored : keys) by_id.insert_or_assign(stored.keyId, to_face_key(stored));
    const auto* template_key = current_of(keys, FaceKeyPurpose::template_);
    const auto* photo_key = current_of(keys, FaceKeyPurpose::photo);
    if (!template_key || !photo_key) throw FaceKeyError("[ostiarius] 顔鍵の解決に失敗しました");
    return LocalFaceKeys(to_face_key(*template_key), to_face_key(*photo_key), std::move(by_id));
}, data_dir, now); /* augur-inject:contract-end:155e2466 */ }

Bytes seal_face_value(const FaceKey& key, const Bytes& plain) {
    if (key.key.size() != kKeyBytes) throw SealError("face key must be 32 bytes");
    const std::string nonce = lapilli::crypto::random_bytes(kNonceBytes);
    Bytes out(kNonceBytes + plain.size() + kTagBytes);
    std::memcpy(out.data(), nonce.data(), kNonceBytes);
    CipherCtx c;
    int length = 0;
    if (!c.ctx || EVP_EncryptInit_ex(c.ctx, EVP_aes_256_gcm(), nullptr, nullptr, nullptr) != 1 ||
        EVP_CIPHER_CTX_ctrl(c.ctx, EVP_CTRL_GCM_SET_IVLEN, static_cast<int>(kNonceBytes), nullptr) != 1 ||
        EVP_EncryptInit_ex(c.ctx, nullptr, nullptr, key.key.data(), out.data()) != 1 ||
        (!plain.empty() && EVP_EncryptUpdate(c.ctx, out.data() + kNonceBytes, &length, plain.data(), crypto::openssl_length(plain.size())) != 1) ||
        EVP_EncryptFinal_ex(c.ctx, out.data() + kNonceBytes + length, &length) != 1 ||
        EVP_CIPHER_CTX_ctrl(c.ctx, EVP_CTRL_GCM_GET_TAG, static_cast<int>(kTagBytes), out.data() + kNonceBytes + plain.size()) != 1) {
        throw SealError("AES-256-GCM seal failed");
    }
    return out;
}

Bytes open_face_value(const LocalFaceKeys& keys, std::string_view key_id, const Bytes& sealed) {
    const FaceKey* key = keys.by_id(key_id);
    if (!key) throw SealError("sealed value references an unknown key id");
    if (sealed.size() < kNonceBytes + kTagBytes) throw SealError("sealed value is truncated");
    const std::size_t body = sealed.size() - kNonceBytes - kTagBytes;
    Bytes plain(body);
    Bytes tag(sealed.end() - static_cast<std::ptrdiff_t>(kTagBytes), sealed.end());
    CipherCtx c;
    int length = 0;
    if (!c.ctx || EVP_DecryptInit_ex(c.ctx, EVP_aes_256_gcm(), nullptr, nullptr, nullptr) != 1 ||
        EVP_CIPHER_CTX_ctrl(c.ctx, EVP_CTRL_GCM_SET_IVLEN, static_cast<int>(kNonceBytes), nullptr) != 1 ||
        EVP_DecryptInit_ex(c.ctx, nullptr, nullptr, key->key.data(), sealed.data()) != 1 ||
        (body > 0 && EVP_DecryptUpdate(c.ctx, plain.data(), &length, sealed.data() + kNonceBytes, crypto::openssl_length(body)) != 1) ||
        EVP_CIPHER_CTX_ctrl(c.ctx, EVP_CTRL_GCM_SET_TAG, static_cast<int>(kTagBytes), tag.data()) != 1 ||
        EVP_DecryptFinal_ex(c.ctx, plain.data() + length, &length) != 1) {
        throw SealError("Unsupported state or unable to authenticate data");
    }
    return plain;
}

SealedTemplate seal_face_template(const LocalFaceKeys& keys, const std::vector<float>& embedding) {
    if (embedding.size() != kTemplateDimension) throw SealError("face template dimension mismatch");
    Bytes plain(embedding.size() * sizeof(float));
    std::memcpy(plain.data(), embedding.data(), plain.size());  // Float32Array と同じホストのバイト順 (x64 / arm64 はリトル)
    return {keys.template_key().keyId, seal_face_value(keys.template_key(), plain)};
}

std::vector<float> open_face_template(const LocalFaceKeys& keys, std::string_view key_id, const Bytes& sealed) {
    const Bytes plain = open_face_value(keys, key_id, sealed);
    if (plain.size() != kTemplateDimension * sizeof(float)) throw SealError("face template dimension mismatch");
    std::vector<float> embedding(kTemplateDimension);
    std::memcpy(embedding.data(), plain.data(), plain.size());
    return embedding;
}

} // namespace ostiarius::face
