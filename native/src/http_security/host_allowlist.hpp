// Domain: lan-http-security
#pragma once
// server/http-security/host-allowlist.ts の移植。DNS リバインディング対策の Host ヘッダ検査 (C-16)。
//
// 許可する名前: このホストの非 internal な IPv4 全部、localhost / 127.0.0.1 / [::1]、
// OSTIARIUS_LAN_HOSTNAME (設定時)。port は省略か待受 port (と追加の待受 port) のみ。
//
// Host ヘッダは Node (node:http) と同じく 1 バイト = 1 文字 (latin1) として読む。名前の小文字化は
// JavaScript の toLowerCase のうち、latin1 の範囲に落ちるものだけを再現する (許可する名前と
// 一致しうるのはそれだけなので、許可・拒否の結果は Node 版と変わらない)。

#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace ostiarius::http_security {

struct AllowedHosts {
    std::set<std::string, std::less<>> names;
    std::int64_t port = 0;
    std::vector<std::int64_t> additional_ports;
};

struct HostParts {
    /** 小文字 (UTF-8)。IPv6 は角括弧付き。 */
    std::string name;
    /** 数字列のまま。省略なら空。 */
    std::string port;
};

/** Host ヘッダ値 (latin1 のバイト列) を名前と port に分ける。形が合わなければ nullopt。 */
std::optional<HostParts> split_host(std::string_view host_header);

/** Host ヘッダが許可リストに入るか (C-16)。ヘッダが無いか空なら false。 */
bool is_allowed_host(std::optional<std::string_view> host_header, const AllowedHosts& allowed);

/** このホストに割り当たっている LAN 側 IPv4 (up で loopback でないインタフェース。Node の networkInterfaces と同じ基準)。 */
std::vector<std::string> local_ipv4_addresses();

/** 設定値 (UTF-8) を toLowerCase する。latin1 の範囲に落ちる文字だけを対象にする (上の注記)。 */
std::string lower_host_name(std::string_view utf8);

struct HostAllowlistOptions {
    std::int64_t port = 0;
    std::vector<std::int64_t> additional_ports;
    std::string lan_hostname;
    /** テスト用: LAN IPv4 の検出を差し替える (既定は local_ipv4_addresses)。 */
    std::function<std::vector<std::string>()> detect_addresses;
    /** テスト用: 現在時刻 (ms)。 */
    std::function<std::int64_t()> now;
};

/** 会場の接続先は日によって変わるので、検出結果を 60 秒 cache して作り直す。 */
// Thread-safety: thread-safe。options の関数は lock の中で呼ぶので、その中からこの resolver を呼ばない。
class AllowedHostsResolver {
public:
    static constexpr std::int64_t kRefreshMs = 60'000;

    explicit AllowedHostsResolver(HostAllowlistOptions options);
    AllowedHosts operator()();

private:
    HostAllowlistOptions options_;
    std::mutex mutex_;
    std::optional<AllowedHosts> cached_;
    std::int64_t expires_at_ = 0;
};

} // namespace ostiarius::http_security
