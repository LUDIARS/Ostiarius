// Domain: face-verification
#pragma once
// server/face/local-key.ts の移植。顔テンプレート鍵・顔写真鍵の **ホスト内生成と保管** と AES-256-GCM の封緘。
//
// spec/plan/face-data-local-only.md §3:
//   - 鍵は kiosk ホストで生成し、ホスト外へ出さない。保存は `OSTIARIUS_DATA/face-keys.json` (0600)。
//   - テンプレートと写真は別鍵 (鍵 ID を分ける)。鍵ファイルは過去鍵も持ち、行の key_id から引く。
//   - 鍵の喪失 = 全登録の喪失 (再登録で復旧)。壊れた鍵ファイルは作り直さずに止める。
// 鍵ファイルの形 (JSON・鍵順・2 字下げ) と封緘の形 (`nonce(12) | ciphertext | tag(16)`) は Node 版と同じで、
// どちらが書いたものもどちらでも開ける。

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "store/db.hpp"

namespace ostiarius::face {

using store::Bytes;

/** 鍵ファイル名。バックアップ媒体へ混ぜないことの検査にも使う。 */
inline constexpr std::string_view kFaceKeyFileName = "face-keys.json";
inline constexpr std::size_t kTemplateDimension = 512;

enum class FaceKeyPurpose { template_, photo };

struct FaceKey {
    std::string keyId;
    Bytes key;  // 32 バイト
    FaceKeyPurpose purpose = FaceKeyPurpose::template_;
};

class FaceKeyError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

/** 封緘を開けない (鍵 ID 不明・短すぎる・改ざん)。 */
class SealError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

class LocalFaceKeys {
public:
    LocalFaceKeys(FaceKey template_key, FaceKey photo_key, std::map<std::string, FaceKey> by_id);
    /** 現行のテンプレート鍵 (書き込みに使う)。 */
    const FaceKey& template_key() const noexcept { return template_; }
    /** 現行の写真鍵 (書き込みに使う)。 */
    const FaceKey& photo_key() const noexcept { return photo_; }
    /** 過去鍵を含む鍵 ID 解決 (読み出しに使う)。 */
    const FaceKey* by_id(std::string_view key_id) const;

private:
    FaceKey template_;
    FaceKey photo_;
    std::map<std::string, FaceKey, std::less<>> by_id_;
};

/** `data_dir/face-keys.json` から鍵を読む。用途の鍵が無ければ生成して保存する。now は生成時の createdAt。 */
LocalFaceKeys load_local_face_keys(const std::filesystem::path& data_dir, std::int64_t now = store::system_now_ms());

/** AES-256-GCM で封緘する。戻りは `nonce | ciphertext | tag`。 */
Bytes seal_face_value(const FaceKey& key, const Bytes& plain);
/** 封緘を解く。鍵 ID が解決できない / 改ざんは SealError。 */
Bytes open_face_value(const LocalFaceKeys& keys, std::string_view key_id, const Bytes& sealed);

struct SealedTemplate {
    std::string keyId;
    Bytes sealed;
};

/** 512 次元の埋め込み (float32、リトルエンディアン) をテンプレート鍵で封緘する。 */
SealedTemplate seal_face_template(const LocalFaceKeys& keys, const std::vector<float>& embedding);
/** 封緘済みテンプレートを 512 次元の埋め込みへ戻す。 */
std::vector<float> open_face_template(const LocalFaceKeys& keys, std::string_view key_id, const Bytes& sealed);

} // namespace ostiarius::face
