// Domain: tls-acme-dns01
#include "acme/order.hpp"

#include <vector>

#include "acme/client.hpp"
#include "acme/cloudflare_txt.hpp"
#include "acme/keys.hpp"
#include "config/private_file.hpp"

namespace ostiarius::acme {

namespace {

constexpr std::size_t kMaxKeyFileBytes = 64 * 1024;

PrivateKey load_or_create_account_key(const std::filesystem::path& path) {
    if (std::filesystem::exists(path)) return PrivateKey::from_pem(lapilli::fs::read_file_or_throw(path, kMaxKeyFileBytes));
    auto key = PrivateKey::generate_rsa();
    config::write_private_file(path, key.pem());
    return key;
}

/** 置いた TXT を覚えておき、抜けるときに消す。消せなくても発行の結果は変えない (TTL 120 秒の使い捨て)。 */
class PlacedRecords {
public:
    PlacedRecords(const CloudflareTxt& dns, const Io& io) : dns_(dns), io_(io) {}
    ~PlacedRecords() {
        for (const auto& record : records_) {
            try {
                dns_.remove(record);
            } catch (const std::exception& error) {
                io_.warn("Failed to delete ACME TXT record " + record.name + ": " + error.what());
            }
        }
    }
    PlacedRecords(const PlacedRecords&) = delete;
    PlacedRecords& operator=(const PlacedRecords&) = delete;

    const TxtRecord& place(const std::string& hostname, const std::string& value) { return records_.emplace_back(dns_.create(hostname, value)); }

private:
    const CloudflareTxt& dns_;
    const Io& io_;
    std::vector<TxtRecord> records_;
};

} // namespace

void issue_certificate(const IssueOptions& options, const Io& io) {
    Client client(options.directory_url, load_or_create_account_key(options.account_key_path), io);
    client.create_account(options.email);
    const auto certificate_key = PrivateKey::generate_rsa();
    const auto request = certificate_key.certificate_request(options.hostname);
    const Order order = client.create_order(options.hostname);

    const CloudflareTxt dns(options.cloudflare_token, io);
    PlacedRecords placed(dns, io);
    for (const auto& authorization : client.authorizations(order)) {
        if (!authorization.dns_challenge) throw AcmeError("ACME did not offer a DNS-01 challenge for " + authorization.identifier);
        const std::string value = client.dns_value(*authorization.dns_challenge);
        const TxtRecord& record = placed.place(authorization.identifier, value);
        dns.wait_for_propagation(record.name, value);
        client.verify_dns(authorization, value);
        client.complete(*authorization.dns_challenge);
        client.wait_until_valid(*authorization.dns_challenge);
    }
    const std::string fullchain = client.certificate(client.finalize(order, request));
    lapilli::fs::write_file(options.output_dir / "fullchain.pem", fullchain);
    config::write_private_file(options.output_dir / "privkey.pem", certificate_key.pem());
}

} // namespace ostiarius::acme
