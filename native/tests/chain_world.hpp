// Domain: process-chain
#pragma once
// 画面から始めるチェーンの試験で使う、偽の外のサービスと、封筒の読み方。

#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "lapilli/json.hpp"
#include "server/app.hpp"
#include "server/fetch.hpp"

namespace ostiarius::test {

using lapilli::Json;

/** 本物の fetch と同じく、待つ間は実行権を手放す。止めた path は、放すまで答えない。 */
// Thread-safety: thread-safe
class FakeOutside {
public:
    explicit FakeOutside(server::Turn& turn) : turn_(turn) {}
    void reply(const std::string& path, int status, const Json& body) {
        const std::lock_guard lock(mutex_);
        replies_[path].status = status;
        replies_[path].body = lapilli::json::stringify(body);
    }
    void hold(const std::string& path) {
        const std::lock_guard lock(mutex_);
        held_ = path;
    }
    void release() {
        const std::lock_guard lock(mutex_);
        held_.clear();
        changed_.notify_all();
    }
    int calls(const std::string& path) {
        const std::lock_guard lock(mutex_);
        return calls_[path];
    }
    server::Fetch fetch() {
        return [this](const std::string& url, const portus::FetchRequest&) {
            const server::Turn::Release release(turn_);
            const auto path = url.substr(url.find('/', url.find("//") + 2));
            std::unique_lock lock(mutex_);
            ++calls_[path];
            changed_.notify_all();
            changed_.wait(lock, [&] { return held_ != path; });
            const auto found = replies_.find(path);
            if (found == replies_.end()) throw portus::FetchError("unreachable");
            return found->second;
        };
    }

private:
    server::Turn& turn_;
    std::mutex mutex_;
    std::condition_variable changed_;
    std::map<std::string, portus::FetchResponse> replies_;
    std::map<std::string, int> calls_;
    std::string held_;
};

struct Answer {
    int status = 0;
    Json body;
    [[nodiscard]] std::string state() const { return body.value("chainState", std::string()); }
    [[nodiscard]] std::string refused() const { return body.contains("error") ? body.at("error").value("code", std::string()) : std::string(); }
};

/** この PC の画面からの要求 1 つ。 */
inline Answer ask(server::App& app, const std::string& method, const std::string& target, const Json& body, const std::vector<std::pair<std::string, std::string>>& headers) {
    server::Request request;
    request.method = method;
    request.target = target;
    request.headers.add("host", "localhost:17590");
    for (const auto& [name, value] : headers) request.headers.add(name, value);
    request.remote_address = "127.0.0.1";
    if (method == "POST") request.body = lapilli::json::stringify(body);
    auto admitted = app.admit(request);
    const auto response = std::holds_alternative<server::Response>(admitted) ? std::get<server::Response>(admitted)
                                                                            : app.handle(request, std::get<server::App::Admitted>(admitted));
    return {response.status, lapilli::json::try_parse(response.body).value_or(Json())};
}

inline std::unique_ptr<server::App> make_app(server::Turn& turn) {
    server::AppOptions options;
    options.allowed_hosts = [] { return ostiarius::http_security::AllowedHosts{{"localhost"}, 17590, {}}; };
    return std::make_unique<server::App>(turn, std::move(options));
}

/** 終わるまで読む。 */
inline Answer read_to_end(const std::function<Answer()>& read) {
    Answer out;
    for (int i = 0; i < 200; ++i) {
        out = read();
        if (out.status != 200 || out.state() != "pending") break;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    return out;
}

inline std::string chain_id(int number) {
    return "0f8fad5b-d9cb-469f-a165-7086772895" + std::to_string(10 + number);
}

inline Json ctx(const std::string& id) { return Json{{"chain", id}, {"call", "1"}, {"unitLimit", 256}}; }

/** 段の状態と、失敗の理由・残った副作用 ("failed:policy-changed:none")。 */
inline std::string step(const Answer& answer, const std::string& name) {
    for (const auto& row : answer.body.at("trace")) {
        if (row.at("name") != Json(name)) continue;
        auto out = row.at("status").get<std::string>();
        if (row.contains("error")) out += ":" + row.at("error").at("kind").get<std::string>() + ":" + row.value("effect", std::string("-"));
        return out;
    }
    return "none";
}

inline std::string read_file(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

} // namespace ostiarius::test
