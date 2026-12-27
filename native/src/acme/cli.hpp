// Domain: tls-acme-dns01
#pragma once
// server/acme/cli.ts・renewal.ts の移植。`ostiarius-native tls issue|renew` の中身。

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "acme/io.hpp"
#include "acme/order.hpp"
#include "config/env.hpp"

namespace ostiarius::acme {

/** 今の証明書を取り直すべきか。無い・読めない・期限まで renew_before_days 以内なら true。 */
bool should_renew(std::string_view certificate_pem, double renew_before_days, std::int64_t now);

/** 終わったら標準出力に出す 1 行を返す。失敗は例外 (文言をそのまま運用者に見せる)。 */
std::string run_cli(const std::vector<std::string>& args, const config::Env& env, const Io& io);

} // namespace ostiarius::acme
