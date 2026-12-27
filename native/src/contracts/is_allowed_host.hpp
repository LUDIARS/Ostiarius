// Domain: lan-http-security
#pragma once
// C-16 is_allowed_host: 許可するのは名前が許可リストにあり、port が省略・待受 port・追加の待受 port のものだけ。
// (TS 版の契約は追加の待受 port を見ていなかった。LAN HTTPS の port で違反を誤って記録するので両方を直した。)
#include "contracts/contract_runtime.hpp"
#include "http_security/host_allowlist.hpp"

namespace ostiarius::contracts {
inline const auto is_allowed_host_checks = augur::post_only([](bool result, const auto& host, const auto& allowed) -> augur::Verdict {
    bool expected = false;
    if (host && !host->empty()) {
        std::string_view text = *host;
        const auto space = [](char c) { return (c >= '\t' && c <= '\r') || c == ' ' || c == '\xA0'; };
        while (!text.empty() && space(text.front())) text.remove_prefix(1);
        while (!text.empty() && space(text.back())) text.remove_suffix(1);
        if (const auto parsed = http_security::split_host(text); parsed && allowed.names.count(parsed->name) > 0) {
            expected = parsed->port.empty() || parsed->port == std::to_string(allowed.port);
            for (const auto port : allowed.additional_ports) expected = expected || parsed->port == std::to_string(port);
        }
    }
    if (result == expected) return augur::pass();
    return augur::fail(expected ? "an allow-listed host was rejected" : "a host outside the allowlist was accepted");
});
}
