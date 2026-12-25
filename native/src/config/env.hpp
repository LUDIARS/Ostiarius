// Domain: gateway-bootstrap
#pragma once
// 環境変数の読み口。TS の `Record<string, string | undefined>` (process.env) の代わり。
// テストは map から作った Env を渡す。

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ostiarius::config {

using Env = std::function<std::optional<std::string>(std::string_view name)>;

/** プロセスの環境変数。 */
Env process_env();

/** コマンドの引数 (実行ファイル名を除く)。Windows でも UTF-8 で返す。 */
std::vector<std::string> process_args(int argc, char** argv);

/** 固定の表から引く (テスト用)。 */
Env env_from_map(std::map<std::string, std::string, std::less<>> values);

} // namespace ostiarius::config
