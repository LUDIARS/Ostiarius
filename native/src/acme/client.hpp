// Domain: tls-acme-dns01
#pragma once
// RFC 8555 (ACME) のクライアント。Node 版が使う acme-client 5.4.0 (npm) のうち、server/acme/order.ts が呼ぶ部分に当たる。
// 要求の列・JWS の形・待ち方・失敗の文言をそろえる。

#include <cstdint>
#include <functional>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "acme/io.hpp"
#include "acme/keys.hpp"
#include "lapilli/json.hpp"

namespace ostiarius::acme {

class AcmeError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

struct Challenge {
    std::string url;
    std::string token;
};
struct Authorization {
    /** 確かめる対象のホスト名。 */
    std::string identifier;
    /** 相手が DNS-01 を出さなければ nullopt。 */
    std::optional<Challenge> dns_challenge;
};
struct Order {
    std::string url;
    std::string finalize;
    std::string status;
    std::string certificate;
    std::vector<std::string> authorizations;
};

class Client {
public:
    Client(std::string directory_url, PrivateKey account_key, const Io& io)
        : directory_url_(std::move(directory_url)), key_(std::move(account_key)), io_(io) {}

    /** 利用規約に同意してアカウントを作る (同じ鍵のアカウントがあれば、その連絡先を更新する)。 */
    void create_account(const std::string& email);
    Order create_order(const std::string& hostname);
    std::vector<Authorization> authorizations(const Order& order);
    /** DNS-01 の TXT に置く値: base64url(sha256(token.thumbprint))。 */
    std::string dns_value(const Challenge& challenge) const;
    /** 自分から見て TXT が引けるまで待つ (相手に確かめさせて失敗すると、その order は使えなくなる)。 */
    void verify_dns(const Authorization& authorization, const std::string& expected);
    void complete(const Challenge& challenge);
    void wait_until_valid(const Challenge& challenge) { wait_for_status(challenge.url); }
    Order finalize(const Order& order, const std::string& csr_der);
    /** 証明書の列 (PEM)。 */
    std::string certificate(Order order);

private:
    struct Reply {
        int status = 0;
        portus::Headers headers;
        std::string text;
        std::optional<lapilli::Json> json;
    };

    Reply request(const std::string& url, const std::string& method, const std::string& body = {});
    std::string resource(const std::string& name);
    std::string new_nonce();
    std::string signed_body(const std::string& url, const std::optional<lapilli::Json>& payload, const std::string& nonce, bool uses_account) const;
    /** 署名して送る。古い nonce を断られたら、新しい nonce でやり直す。allowed に無い状態なら AcmeError。 */
    Reply post(const std::string& url, const std::optional<lapilli::Json>& payload, const std::vector<int>& allowed, bool uses_account = true);
    lapilli::Json wait_for_status(const std::string& url);
    /** 失敗したら間を空けて繰り返す。 */
    void retry(const std::function<void()>& attempt);

    std::string directory_url_;
    PrivateKey key_;
    const Io& io_;
    std::optional<lapilli::Json> directory_;
    std::string account_url_;
};

} // namespace ostiarius::acme
