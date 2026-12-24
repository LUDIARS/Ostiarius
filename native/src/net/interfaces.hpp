// Domain: lan-https-endpoint
#pragma once
// os.networkInterfaces() の代わり。libuv (Node) と同じ基準で、動いているインタフェースだけを返す。
//   POSIX: IFF_UP かつ IFF_RUNNING。Windows: OperStatus が up。名前は Node と同じ (POSIX は eth0、Windows は「Wi-Fi」などの表示名)。

#include <string>
#include <string_view>
#include <vector>

namespace ostiarius::net {

struct InterfaceAddress {
    /** UTF-8 */
    std::string name;
    std::string address;
    bool is_ipv4 = true;
    /** loopback インタフェースか。 */
    bool internal = false;
    int prefix_length = 0;
};

/** OS が返した順。Node 版は名前ごとの表なので、同じ名前の並びは最初に現れた位置にまとめる。 */
std::vector<InterfaceAddress> network_interfaces();

/** RFC1918 の IPv4 か (リンクローカルと loopback は含まない)。 */
bool is_rfc1918_ipv4(std::string_view address);

/** UDP の connect で OS に送信元を選ばせる (パケットは送らない)。経路が無ければ空。 */
std::string default_route_ipv4();

} // namespace ostiarius::net
