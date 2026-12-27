// Domain: face-verification
#pragma once
// server/face/sidecar-client.ts の移植。顔の検出・生体性・特徴量を出す face-sidecar (同じホストの別プロセス) の HTTP クライアント。

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "face/challenge.hpp"
#include "server/fetch.hpp"

namespace ostiarius::face {

struct SidecarHealth {
    bool ok = false;
    std::string model_id;
};

struct SidecarFace {
    bool passes_quality = false;
    /** 品質で落ちた最初の理由。 */
    std::optional<std::string> quality_hint;
    double liveness = 0;
    /** base64 の float32 x 512。 */
    std::optional<std::string> embedding;
    FaceSignals signals;
};

/** 画像 1 枚から取り出した特徴量。顔が無ければ embedding は nullopt。 */
struct SidecarEmbedding {
    std::optional<std::string> embedding;
    bool passes_quality = false;
};

/** 応答が 2xx でない・約束した形でない。 */
class SidecarError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

class SidecarClient {
public:
    SidecarClient(std::string base_url, server::Fetch fetch) : base_url_(std::move(base_url)), fetch_(std::move(fetch)) {}

    /** 届かなければ ok = false (例外にしない)。 */
    SidecarHealth health() const;
    /** 最初の顔だけを返す。顔が無ければ nullopt。届かなければ portus::FetchError。 */
    std::optional<SidecarFace> analyze(std::string_view frame, std::string_view want) const;
    SidecarEmbedding embed(std::string_view image) const;

private:
    std::string base_url_;
    server::Fetch fetch_;
};

/** 2048 バイトちょうどに読めなければ nullopt。 */
std::optional<std::vector<float>> decode_face_embedding(const std::optional<std::string>& base64);

} // namespace ostiarius::face
