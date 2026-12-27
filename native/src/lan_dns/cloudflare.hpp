// Domain: lan-dns-publication
#pragma once
// server/lan-dns/cloudflare.ts・startup.ts の移植。設定したホスト名の A レコード 1 つだけを管理する。
// 書き込みは結果が分からなくても繰り返さない。失敗の文言に token・相手の本文・通信の詳細を入れない。

#include <string>

#include "lan_dns/config.hpp"
#include "server/fetch.hpp"

namespace ostiarius::lan_dns {

/** 戻り値は "created" / "updated" / "unchanged"。既にあるレコードと食い違えば、変えずに LanDnsError。 */
std::string sync_record(const Config& config, const std::string& address, const server::Fetch& fetch);

/** 資源を確保する前に呼ぶ。失敗したら起動しない (古い経路を案内しない)。設定が無ければ "off"。 */
std::string update_at_startup(const config::Env& env, const server::Fetch& fetch, const std::vector<net::InterfaceAddress>& interfaces);

} // namespace ostiarius::lan_dns
