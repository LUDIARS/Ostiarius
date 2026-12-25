// Domain: native-runtime
#pragma once
// 外部サービスへの HTTP(S)。Node 版の fetch の代わりに注入する (テストは偽物を渡す)。

#include <functional>
#include <memory>
#include <string>

#include "portus/net.hpp"
#include "server/turn.hpp"

namespace ostiarius::server {

/** 画面や呼び出し元が待っている間に、外を一回呼ぶ上限。 */
constexpr int kScreenTimeoutMs = 8'000;
/** 裏で動く同期と再送が、外を一回呼ぶ上限。 */
constexpr int kSyncTimeoutMs = 15'000;
/** 死活の口が、外を一回呼ぶ上限。 */
constexpr int kHealthTimeoutMs = 1'000;

/** 通信できなければ portus::FetchError。リダイレクトには従わない (Node 版の fetch は従う。相手は固定の API だけ)。 */
using Fetch = std::function<portus::FetchResponse(const std::string& url, const portus::FetchRequest& request)>;

/** 待つ間は実行権を手放し、`cancel` が立てば打ち切る本物の実装。 */
Fetch make_fetch(Turn& turn, portus::FetchCancelFlag cancel);

} // namespace ostiarius::server
