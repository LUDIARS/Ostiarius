// Domain: cernere-integration
#include "cernere/profile_client.hpp"

#include <cmath>
#include <exception>
#include <stdexcept>

#include "http_security/nonce.hpp"
#include "lapilli/js_math.hpp"
#include "lapilli/text.hpp"
#include "server/message.hpp"
#include "server/stoppable_wait.hpp"

namespace ostiarius::cernere {

using lapilli::Json;

namespace {

constexpr const char* kProfileProject = "vantan_user";
constexpr const char* kColumns[] = {"department_name", "grade", "name", "desired_job"};
/** 止めるときに相手の close を待つ長さ。 */
constexpr std::chrono::milliseconds kCloseTimeout{500};

/** http(s) の URL を同じ相手の ws(s) に読み替える。 */
std::string project_socket_url(const std::string& base_url) { return "ws" + base_url.substr(std::string_view("http").size()) + "/ws/project"; }

} // namespace

Json profile_request(const std::string& user_id) {
    if (lapilli::text::js_trim(user_id).empty()) throw std::invalid_argument("getVantanUserProfile: userId is required");
    Json columns = Json::array();
    for (const char* column : kColumns) columns.push_back(column);
    return Json{{"userId", user_id}, {"targetProjectKey", kProfileProject}, {"columns", std::move(columns)}};
}

std::optional<checkin::VantanUserProfile> profile_from(const Json& payload) {
    bool has_value = false;
    for (const char* column : kColumns) {
        const auto* value = server::field(payload, column);
        has_value = has_value || (value && !value->is_null());
    }
    if (!has_value) return std::nullopt;
    checkin::VantanUserProfile out;
    out.department_name = server::string_field(payload, "department_name").value_or("");
    out.name = server::string_field(payload, "name").value_or("");
    if (const auto* grade = server::field(payload, "grade")) {
        if (grade->is_number()) out.grade = lapilli::json::js_number_value(*grade);
        if (grade->is_string()) {
            const double number = lapilli::js_math::js_to_number(grade->get<std::string>());
            if (std::isfinite(number)) out.grade = number;
        }
    }
    return out;
}

ProfileClient::ProfileClient(ProfileClientConfig config, server::Fetch fetch, server::Turn& turn, std::function<void(const std::string& line)> log)
    : config_(std::move(config)), fetch_(std::move(fetch)), turn_(turn), log_(std::move(log)),
      thread_([this](const std::stop_token& stop) { run(stop); }) {}

ProfileClient::~ProfileClient() {
    close();
    thread_.join();
}

void ProfileClient::close() {
    thread_.request_stop();
    const std::lock_guard lock(mutex_);
    fail_pending("VantanUserClient closed");
}

void ProfileClient::run(const std::stop_token& stop) {
    const std::string delay = std::to_string(config_.reconnect_delay.count()) + "ms 後に";
    const char* failed = "connect 失敗 (起動時)";
    do {
        try {
            const auto connection = connect(stop);
            log_("[ostiarius] vantan_user project WS connected");
            std::unique_lock lock(mutex_);
            changed_.wait(lock, stop, [&] { return connection->is_closed; });
            if (stop.stop_requested()) {
                connection->socket->close();
                changed_.wait_for(lock, kCloseTimeout, [&] { return connection->is_closed; });
                return;
            }
            log_("[ostiarius] vantan_user project WS 切断 (code=" + std::to_string(connection->close_code) + ") — " + delay + "再接続");
        } catch (const std::exception& error) {
            if (stop.stop_requested()) return;
            log_(std::string("[ostiarius] vantan_user project ") + failed + ": " + error.what() + " — " + delay + "再試行");
        }
        failed = "再接続失敗";
    } while (server::wait_unless_stopped(stop, config_.reconnect_delay));
}

std::string ProfileClient::project_token() {
    portus::FetchRequest request;
    request.timeout_ms = server::kScreenTimeoutMs;
    request.method = "POST";
    request.headers = {{"content-type", "application/json"}};
    request.body = lapilli::json::stringify(
        Json{{"grant_type", "project_credentials"}, {"client_id", config_.client_id}, {"client_secret", config_.client_secret}});
    const server::Turn::Hold hold(turn_);
    const auto response = fetch_(config_.cernere_base_url + "/api/auth/login", request);
    if (!response.ok()) throw std::runtime_error("cernere project login failed: HTTP " + std::to_string(response.status));
    auto token = server::string_field(lapilli::json::try_parse(response.body), "accessToken");
    if (!token || token->empty()) throw std::runtime_error("cernere project login response missing accessToken");
    return *std::move(token);
}

/** つながるまで待つ。つながらなければ例外。 */
std::shared_ptr<ProfileClient::Connection> ProfileClient::connect(const std::stop_token& stop) {
    portus::WebSocketClientOptions options;
    options.protocols = {"bearer", project_token()};
    const auto connection = std::make_shared<Connection>();
    std::exception_ptr refused;
    // コールバックを付け終える前に事象が起きないよう、ソケットのスレッドで始める。
    sockets_.loop().dispatch_sync([&] {
        try {
            connection->socket = portus::connect_websocket(sockets_.loop(), project_socket_url(config_.cernere_base_url), options);
            watch(*connection->socket, connection);
        } catch (...) {
            refused = std::current_exception();
        }
    });
    if (refused) std::rethrow_exception(refused);
    std::unique_lock lock(mutex_);
    changed_.wait(lock, stop, [&] { return connection->is_open || connection->is_closed; });
    if (connection->is_open) return connection;
    if (!connection->is_closed) {
        connection->socket->terminate();
        throw std::runtime_error("VantanUserClient closed");
    }
    if (!connection->error.empty()) throw std::runtime_error("vantan_user project WS error: " + connection->error);
    throw std::runtime_error("vantan_user project WS closed before open (code=" + std::to_string(connection->close_code) + ")");
}

void ProfileClient::watch(portus::WebSocket& socket, const std::shared_ptr<Connection>& connection) {
    // Connection と WebSocket が互いを持ち続けないよう、コールバックからは弱く指す。
    const std::weak_ptr<Connection> weak = connection;
    const auto update = [this, weak](const auto& change) {
        const auto target = weak.lock();
        if (!target) return;
        const std::lock_guard lock(mutex_);
        change(*target, target);
        changed_.notify_all();
    };
    socket.on_open = [this, update] {
        update([this](Connection& target, const std::shared_ptr<Connection>& shared) {
            target.is_open = true;
            current_ = shared;
        });
    };
    socket.on_error = [update](const std::string& message) {
        update([&](Connection& target, const std::shared_ptr<Connection>&) { target.error = message; });
    };
    socket.on_close = [this, update](int code, std::string_view) {
        update([&](Connection& target, const std::shared_ptr<Connection>& shared) {
            target.is_closed = true;
            target.close_code = code;
            if (current_ != shared) return;
            current_.reset();
            fail_pending("vantan_user project WS disconnected");
        });
    };
    socket.on_message = [this, weak](std::string_view data, bool is_binary) {
        if (is_binary) return;
        const auto message = lapilli::json::try_parse(data);
        if (server::string_field(message, "type") != "ping") return receive(message);
        Json pong{{"type", "pong"}};
        if (const auto* sent_at = server::field(message, "ts")) pong["ts"] = *sent_at;
        if (const auto target = weak.lock()) target->socket->send(lapilli::json::stringify(pong));
    };
}

void ProfileClient::receive(const std::optional<Json>& message) {
    const auto type = server::string_field(message, "type");
    const std::lock_guard lock(mutex_);
    const auto id = server::string_field(message, "request_id");
    const auto found = id ? pending_.find(*id) : pending_.end();
    if (found == pending_.end()) return;
    Answer& answer = *found->second;
    pending_.erase(found);
    answer.is_done = true;
    if (type == "module_response") {
        const auto* payload = server::field(message, "payload");
        answer.payload = payload ? *payload : Json(nullptr);
    } else if (type == "error") {
        answer.error = server::string_field(message, "message").value_or("cernere module_request failed");
    } else {
        answer.error = "unexpected cernere WS response type: " + type.value_or("undefined");
    }
    changed_.notify_all();
}

/** mutex_ を持って呼ぶ。 */
void ProfileClient::fail_pending(const std::string& error) {
    for (auto& [id, answer] : pending_) {
        answer->error = error;
        answer->is_done = true;
    }
    pending_.clear();
    changed_.notify_all();
}

std::optional<checkin::VantanUserProfile> ProfileClient::get(const std::string& user_id) {
    auto payload = profile_request(user_id);
    const server::Turn::Release release(turn_);
    std::unique_lock lock(mutex_);
    if (!current_ || thread_.get_stop_token().stop_requested()) throw std::runtime_error("vantan_user project WS is not connected");
    const std::string id = "ostiarius-" + std::to_string(http_security::system_now_ms()) + "-" + std::to_string(sequence_++);
    Answer answer;
    pending_.emplace(id, &answer);
    current_->socket->send(lapilli::json::stringify(
        Json{{"type", "module_request"}, {"request_id", id}, {"module", kProfileModule}, {"action", kProfileAction},
             {"payload", std::move(payload)}}));
    if (!changed_.wait_for(lock, config_.request_timeout, [&] { return answer.is_done; })) {
        pending_.erase(id);
        throw std::runtime_error(std::string("cernere module_request timed out: ") + kProfileModule + "." + kProfileAction);
    }
    if (!answer.payload) throw std::runtime_error(answer.error);
    return profile_from(*answer.payload);
}

} // namespace ostiarius::cernere
