// Domain: lan-https-endpoint
#pragma once
// C-8 detect_lan_base_url(options): 曖昧なまま誤った経路を広告しない。広告してよいのは証明書のホスト名か、会場 LAN の
// private IPv4 だけ。決められないときは値なし。
#include "contracts/contract_runtime.hpp"
#include "net/interfaces.hpp"

namespace ostiarius::contracts {
inline const auto detect_lan_base_url_checks = augur::post_only([](const std::optional<std::string>& url, const auto& options) -> augur::Verdict {
    if (!url) return augur::pass();
    const std::string scheme = options.protocol + "://";
    if (!url->starts_with(scheme)) return augur::fail("the advertised scheme must match the TLS mode");
    const std::string port = ":" + std::to_string(options.port);
    if (url->size() < scheme.size() + port.size() || !url->ends_with(port)) return augur::fail("the advertised port must be the listening port");
    const std::string host = url->substr(scheme.size(), url->size() - scheme.size() - port.size());
    if (!options.hostname.empty()) {
        return host == options.hostname ? augur::pass() : augur::fail("the certificate hostname must be advertised verbatim");
    }
    return net::is_rfc1918_ipv4(host) ? augur::pass() : augur::fail("only a private IPv4 may be advertised as the LAN URL");
});
}
