// Domain: lan-https-endpoint
#pragma once
// C-7 resolve_tls_config: off のときだけ無効、required のときだけ有効で、有効なら 3 値が揃い
// ホスト名に scheme・port・path が無い。TS 版の postThrow (エラー文に鍵を載せない) は C++ の
// 実行時契約に無いが、TlsConfigError の文言は固定文で設定値を含まないので構造上満たす。
#include "contracts/contract_runtime.hpp"
#include "lapilli/text.hpp"

namespace ostiarius::contracts {
inline const auto resolve_tls_config_checks = augur::post_only([](const auto& config, const auto& env) -> augur::Verdict {
    const auto raw = env("OSTIARIUS_TLS_MODE");
    std::string mode = raw ? lapilli::text::js_trim(*raw) : std::string();
    if (mode.empty()) mode = "off";
    if (!config.enabled) return mode == "off" ? augur::pass() : augur::fail("TLS must stay disabled only when the mode is off");
    if (mode != "required") return augur::fail("TLS must be enabled only for the required mode");
    if (config.hostname.empty() || config.certificate_pem.empty() || config.private_key_pem.empty()) {
        return augur::fail("an enabled TLS config must carry hostname, certificate and private key");
    }
    for (const char c : config.hostname) {
        if (c == ':' || c == '/' || c == ' ' || (c >= '\t' && c <= '\r')) return augur::fail("hostname must not carry a scheme, port or path");
    }
    return augur::pass();
});
}
