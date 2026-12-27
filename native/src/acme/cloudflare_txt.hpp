// Domain: tls-acme-dns01
#pragma once
// server/acme/cloudflare-dns.ts の移植。DNS-01 の TXT を Cloudflare に置き、権威サーバーに行き渡るまで待つ。

#include <stdexcept>
#include <string>
#include <string_view>

#include "acme/io.hpp"
#include "lapilli/json.hpp"

namespace ostiarius::acme {

class CloudflareError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

struct TxtRecord {
    std::string id;
    std::string name;
    std::string zone_id;
};

/** ホスト名の後ろ 2 つのラベル。 */
std::string derive_zone_name(std::string_view hostname);
std::string challenge_record_name(std::string_view hostname);

class CloudflareTxt {
public:
    CloudflareTxt(std::string api_token, const Io& io) : api_token_(std::move(api_token)), io_(io) {}

    TxtRecord create(const std::string& hostname, const std::string& value) const;
    void remove(const TxtRecord& record) const;
    /** 120 秒待っても引けなければ CloudflareError。 */
    void wait_for_propagation(const std::string& record_name, const std::string& expected) const;

private:
    lapilli::Json call(const std::string& path, const std::string& method = "GET", const std::string& body = {}) const;

    std::string api_token_;
    const Io& io_;
};

} // namespace ostiarius::acme
