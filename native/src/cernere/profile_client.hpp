// Domain: cernere-integration
#pragma once
// server/vantan-user-client.ts の移植。Cernere に project として WebSocket (`/ws/project`) で常時つなぎ、vantan_user の
// 学生プロフィールを読む (簡易チェックインの確認画面用、読み取りだけ)。
//
// あれば良い機能なので、つながらなくても起動とチェックインは止めない。切れたら一定の間隔でつなぎ直す。

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <stop_token>
#include <string>
#include <thread>

#include "checkin/login_checkin.hpp"
#include "lapilli/json.hpp"
#include "portus/event_loop.hpp"
#include "portus/ws.hpp"
#include "server/fetch.hpp"
#include "server/turn.hpp"

namespace ostiarius::cernere {

struct ProfileClientConfig {
    /** 末尾スラッシュ無し。 */
    std::string cernere_base_url;
    std::string client_id;
    std::string client_secret;
    std::chrono::milliseconds reconnect_delay{5'000};
    std::chrono::milliseconds request_timeout{10'000};
};

/** プロフィールを読む操作。/ws/project でも、サービスどうしの接続でも同じ。 */
inline constexpr const char* kProfileModule = "managed_project";
inline constexpr const char* kProfileAction = "get_user_data";
/** user_id が空なら std::invalid_argument。 */
lapilli::Json profile_request(const std::string& user_id);

/** module_response の payload (Cernere の列名) を読む。行が無い・全部の列が空なら nullopt。 */
std::optional<checkin::VantanUserProfile> profile_from(const lapilli::Json& payload);

// Thread-safety: thread-safe。get は実行権 (Turn) を持って呼び、答えを待つ間だけ手放す。fetch と log の中から get を呼ばない。
class ProfileClient {
public:
    /** つなぎ始める。fetch は実行権を手放して待つもの (project のログインに使う)。 */
    ProfileClient(ProfileClientConfig config, server::Fetch fetch, server::Turn& turn, std::function<void(const std::string& line)> log);
    ~ProfileClient();
    ProfileClient(const ProfileClient&) = delete;
    ProfileClient& operator=(const ProfileClient&) = delete;

    /** 実行権を持って呼ぶ (答えを待つ間は手放す)。未接続・切断・時間切れ・Cernere の拒否は例外。 */
    std::optional<checkin::VantanUserProfile> get(const std::string& user_id);
    /** 接続を閉じ、待っている get を失敗させ、つなぎ直しを止める。待たずに戻る。 */
    void close();

private:
    struct Answer {
        std::optional<lapilli::Json> payload;
        std::string error;
        bool is_done = false;
    };
    /** 接続 1 本の様子。 */
    struct Connection {
        std::shared_ptr<portus::WebSocket> socket;
        bool is_open = false;
        bool is_closed = false;
        int close_code = 0;
        std::string error;
    };

    void run(const std::stop_token& stop);
    std::string project_token();
    std::shared_ptr<Connection> connect(const std::stop_token& stop);
    void watch(portus::WebSocket& socket, const std::shared_ptr<Connection>& connection);
    void receive(const std::optional<lapilli::Json>& message);
    void fail_pending(const std::string& error);

    ProfileClientConfig config_;
    server::Fetch fetch_;
    server::Turn& turn_;
    std::function<void(const std::string& line)> log_;
    /** 下の 3 つを守る。実行権を持ったままでは取らない。 */
    std::mutex mutex_;
    std::condition_variable_any changed_;
    std::shared_ptr<Connection> current_;
    std::map<std::string, Answer*, std::less<>> pending_;
    std::uint64_t sequence_ = 0;
    /** 止める順: 接続を仕切るスレッド → ソケットのスレッド → 上の状態。 */
    portus::LoopThread sockets_;
    std::jthread thread_;
};

} // namespace ostiarius::cernere
