// Domain: cernere-integration
#pragma once
// 会場が、自分の資格で Cernere に頼む一括の読み取りと同意の撤回。運び方 (HTTP か、サービスどうしの接続) を、頼む側から隠す。

#include <chrono>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>

#include "cernere/service_token.hpp"
#include "lapilli/json.hpp"

namespace ostiarius::cernere {

enum class IdentityCommand : std::uint8_t { roster, passkey_export, face_consents, face_revocations, revoke_face_consent };

struct IdentityAnswer {
    /** 成功したときの答え。 */
    std::optional<lapilli::Json> body;
    /** 断られた理由 (表示用)。 */
    std::string failure;
    /** 相手がその操作を知らない。 */
    bool is_unknown = false;
};

/**
 * payload の値は文字列。実行権を持って呼び、待つ間は手放す。timeout が無ければ運ぶ側の既定。
 * 届かない・答えが読めないときは std::runtime_error。
 */
using IdentityCall =
    std::function<IdentityAnswer(IdentityCommand command, const lapilli::Json& payload, std::optional<std::chrono::milliseconds> timeout)>;

/** 今の HTTP の口で頼む。base_url は末尾スラッシュ無し。 */
IdentityCall identity_over_http(std::string base_url, ServiceTokenProvider service_token, server::Fetch fetch);

} // namespace ostiarius::cernere
