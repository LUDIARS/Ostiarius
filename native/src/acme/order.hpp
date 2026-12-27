// Domain: tls-acme-dns01
#pragma once
// server/acme/order.ts の移植。DNS-01 で証明書を取り、PEM のファイルに書く。登録先 (Vault など) は触らない。

#include <filesystem>
#include <string>

#include "acme/io.hpp"

namespace ostiarius::acme {

struct IssueOptions {
    std::filesystem::path account_key_path;
    std::string cloudflare_token;
    std::string directory_url;
    std::string email;
    std::string hostname;
    std::filesystem::path output_dir;
};

/** `fullchain.pem` と `privkey.pem` を書く。置いた TXT は、成否にかかわらず片付ける。 */
void issue_certificate(const IssueOptions& options, const Io& io);

} // namespace ostiarius::acme
