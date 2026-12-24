// Domain: lan-https-endpoint
#pragma once
// server/lan-route.ts の移植。会場端末が今つながっている LAN で、ブラウザから届く URL を求める。
// Wi-Fi のインタフェースを優先し、無ければ OS の既定経路、それも無ければ候補が 1 つのときだけそれを使う。

#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "http_security/nonce.hpp"
#include "net/interfaces.hpp"

namespace ostiarius::net {

struct LanRouteSources {
    std::function<std::vector<InterfaceAddress>()> interfaces = network_interfaces;
    std::function<std::string()> default_route = default_route_ipv4;
};

/** RFC1918 の IPv4 だけを候補にする。決められなければ nullopt。 */
std::optional<std::string> detect_lan_ipv4(const LanRouteSources& sources = {});

struct LanBaseUrlOptions {
    std::int64_t port = 0;
    std::string protocol = "http";
    /** あればアドレスを探さずこの名前を使う。 */
    std::string hostname;
    LanRouteSources sources;
    http_security::Clock now = http_security::system_now_ms;
};

/** 端末のブラウザに見せる URL。決められなければ nullopt。 */
std::optional<std::string> detect_lan_base_url(const LanBaseUrlOptions& options);

/** `/api/health` は定期的に叩かれるので、検出結果を 60 秒 cache する。 */
// Thread-safety: thread-safe。options の関数は lock の中で呼ぶので、その中からこの resolver を呼ばない。
class LanBaseUrlResolver {
public:
    static constexpr std::int64_t kTtlMs = 60'000;

    explicit LanBaseUrlResolver(LanBaseUrlOptions options) : options_(std::move(options)) {}
    std::optional<std::string> operator()();

private:
    LanBaseUrlOptions options_;
    std::mutex mutex_;
    std::optional<std::string> value_;
    std::int64_t expires_at_ = 0;
    bool is_cached_ = false;
};

} // namespace ostiarius::net
