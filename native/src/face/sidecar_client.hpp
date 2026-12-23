#pragma once
// server/face/sidecar-client.ts の移植。顔の検出・生体性・特徴量を出す face-sidecar (同じホストの別プロセス) の HTTP クライアント。

#include <string>

#include "server/fetch.hpp"

namespace ostiarius::face {

struct SidecarHealth {
    bool ok = false;
    std::string model_id;
};

class SidecarClient {
public:
    SidecarClient(std::string base_url, server::Fetch fetch) : base_url_(std::move(base_url)), fetch_(std::move(fetch)) {}

    /** 届かなければ ok = false (例外にしない)。 */
    SidecarHealth health() const;

private:
    std::string base_url_;
    server::Fetch fetch_;
};

} // namespace ostiarius::face
