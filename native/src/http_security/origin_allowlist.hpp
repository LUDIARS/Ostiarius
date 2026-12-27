// Domain: lan-http-security
#pragma once
// server/http-security/origin-allowlist.ts の純関数部分の移植 (C-17)。
// CORS は明示した Origin の許可リストだけ。ワイルドカードや origin でない値は設定の段階で拒否する。

#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace ostiarius::http_security {

class OriginAllowlistError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

/** 許可リストに完全一致した Origin だけを返す。`*` と `null` は常に拒否。 */
std::optional<std::string> resolve_allowed_origin(std::optional<std::string_view> origin,
                                                  const std::vector<std::string>& allowlist);

/** 許可リストにワイルドカードや origin でない値が混ざっていたら OriginAllowlistError (起動を止める)。 */
void assert_origin_allowlist(const std::vector<std::string>& origins);

} // namespace ostiarius::http_security
