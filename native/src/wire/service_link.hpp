// Domain: service-link
#pragma once
// Cernere との、サービスどうしの接続。自分の鍵でつなぎ、セッションを開き続け、この会場の資格で操作を頼む。
// 決まりの正本は Cernere の spec/interface/service-link.md。

#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <string>

#include "cernere/identity_call.hpp"
#include "checkin/login_checkin.hpp"
#include "config/service_link_config.hpp"
#include "lapilli/json.hpp"
#include "server/turn.hpp"

namespace ostiarius::wire {

struct ServiceLinkOptions {
    config::ServiceLinkConfig link;
    std::string client_id;
    std::string client_secret;
    /** 複数のスレッドから呼ばれる。 */
    std::function<void(const std::string& line)> log;
    /** 同じ PC での Cernere の名前 (試験で変える)。 */
    std::string cernere_local_name = "cernere";
};

struct CommandAnswer {
    /** 成功したときの答え。 */
    std::optional<lapilli::Json> result;
    /** 失敗の種類。Cernere の ws-protocol.md の error.code と同じ。 */
    std::string code;
    std::string message;
};

// Thread-safety: thread-safe。command は実行権 (Turn) を持って呼び、答えを待つ間だけ手放す。
class ServiceLink {
public:
    /** つなぎ始める。鍵が読めなければ例外。Cernere に届かなくても例外にせず、つなぎ直しを続ける。 */
    ServiceLink(ServiceLinkOptions options, server::Turn& turn);
    ~ServiceLink();
    ServiceLink(const ServiceLink&) = delete;
    ServiceLink& operator=(const ServiceLink&) = delete;

    /** 自分の公開鍵の指紋。Cernere の登録と見比べる値。 */
    [[nodiscard]] const std::string& key_sha256() const;
    /** セッションを開く間も含めて timeout まで待つ。届かなければ std::runtime_error (届いたかは分からないことがある)。 */
    CommandAnswer command(const std::string& module, const std::string& action, const lapilli::Json& payload, std::chrono::milliseconds timeout);
    /** 頼んだ command の答えを 1 秒まで待ってから、接続を閉じる。届かなかった command と、以後の command は失敗する。 */
    void stop();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

/** 名簿・公開鍵・同意・失効と、同意の撤回を、この接続で頼む。facility_id は payload に無いときに補う。link はこの戻り値より長く生かす。 */
cernere::IdentityCall identity_over_link(ServiceLink& link, std::string facility_id);

/** 簡易チェックインの確認画面に出すプロフィール。断られた・届かないときは例外。 */
std::optional<checkin::VantanUserProfile> profile_over_link(ServiceLink& link, const std::string& user_id);

} // namespace ostiarius::wire
