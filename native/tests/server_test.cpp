// Domain: native-runtime
// 段4: HTTP サーバーの部品のうち、実際の要求で比べる試験 (scripts/native/parity) では確かめにくいもの
// (期限切れ・LAN の選び方・実行権・停止)。経路と守りの応答そのものは parity が Node 版と比べる。
#include <atomic>
#include <chrono>
#include <future>
#include <string>
#include <thread>
#include <vector>

#include "http_security/lan_guard.hpp"
#include "kiosk/authorization.hpp"
#include "kiosk/identity_sessions.hpp"
#include "lapilli/test/check.hpp"
#include "net/lan_route.hpp"
#include "portus/net.hpp"
#include "server/app.hpp"
#include "server/periodic.hpp"
#include "server/portus_server.hpp"
#include "server/request_target.hpp"

namespace {

namespace sec = ostiarius::http_security;
namespace server = ostiarius::server;
namespace kiosk = ostiarius::kiosk;
namespace net = ostiarius::net;
using namespace std::chrono_literals;

std::string path_of(std::string_view target) {
    const auto parsed = server::parse_request_target(target);
    return parsed ? parsed->path : "<400>";
}

server::Request request(std::string method, std::string target, std::vector<std::pair<std::string, std::string>> headers = {},
                        std::string remote = "127.0.0.1", bool is_tls = false) {
    server::Request out;
    out.method = std::move(method);
    out.target = std::move(target);
    out.headers.add("host", "localhost:17590");
    for (const auto& [name, value] : headers) out.headers.add(name, value);
    out.remote_address = std::move(remote);
    out.tls = is_tls;
    return out;
}

struct TestApp {
    server::Turn turn;
    std::int64_t now = 1'000'000;
    server::App app;

    TestApp() : app(turn, options()) {
        app.router().get("/ok", [](server::Context&) { return server::json_response({{"ok", true}}); });
        app.router().get("/throws", [](server::Context&) -> server::Response { throw std::runtime_error("secret detail"); });
    }

    server::AppOptions options() {
        server::AppOptions out;
        out.cors_origins = {"https://pwa.example"};
        out.allowed_hosts = [] { return sec::AllowedHosts{{"localhost"}, 17590, {}}; };
        out.now = [this] { return now; };
        return out;
    }
};

net::InterfaceAddress address(std::string name, std::string value, bool is_internal = false) {
    return {std::move(name), std::move(value), true, is_internal, 24};
}

std::string lan_of(std::vector<net::InterfaceAddress> interfaces, std::string route) {
    net::LanRouteSources sources;
    sources.interfaces = [interfaces] { return interfaces; };
    sources.default_route = [route] { return route; };
    return net::detect_lan_ipv4(sources).value_or("none");
}

} // namespace

LAPILLI_TEST("request targets are read the way node-server and Hono read them") {
    LAPILLI_CHECK_EQ(path_of("/a/./b/../c"), std::string("/a/c"));
    LAPILLI_CHECK_EQ(path_of("/a/%2E%2e/%2e/c?x=/../y"), std::string("/c"));
    LAPILLI_CHECK_EQ(path_of("/a/.."), std::string("/"));
    LAPILLI_CHECK_EQ(path_of("/../../a"), std::string("/a"));
    LAPILLI_CHECK_EQ(path_of("/%61%2Fb%25"), std::string("/a%2Fb%25"));
    LAPILLI_CHECK_EQ(path_of("/a#b"), std::string("/a"));
    LAPILLI_CHECK_EQ(path_of("/%zz%ff"), std::string("/%zz%ff"));
    for (const char* bad : {"", "a", "*", "http://x/", "/a\\b", "/a b", "/\xE3\x81\x82", "/a\x7f"}) {
        LAPILLI_CHECK_EQ(path_of(bad), std::string("<400>"));
    }
    LAPILLI_CHECK_EQ(server::query_value("a=1&a=2&b=%20+", "a").value_or("-"), std::string("1"));
    LAPILLI_CHECK(!server::query_value("a=1", "c"));
}

LAPILLI_TEST("private addresses match lan-guard.ts") {
    for (const char* yes : {"10.0.0.1", "172.16.0.1", "172.31.255.255", "192.168.1.1", "169.254.1.1", "127.0.0.1", "::1", "::ffff:10.0.0.1",
                            "::FFFF:192.168.0.1", "fd00:1::1", "fc00::1", "fe80::1%eth0", "[fe90::1]", " 10.0.0.1 "}) {
        LAPILLI_CHECK(sec::is_private_address(yes));
    }
    for (const char* no : {"", "8.8.8.8", "172.32.0.1", "172.15.0.1", "192.169.0.1", "10.0.0.256", "10.0.0", "2001:db8::1", "::ffff:8.8.8.8", "fec0::1", "fe:80::1"}) {
        LAPILLI_CHECK(!sec::is_private_address(no));
    }
    LAPILLI_CHECK(!sec::is_private_address(std::nullopt));
    LAPILLI_CHECK(!sec::is_lan({true, true, "10.0.0.1"}));
    LAPILLI_CHECK(!sec::is_secure_lan({false, false, "10.0.0.1"}));
    LAPILLI_CHECK(sec::is_secure_lan({true, false, "10.0.0.1"}));
    LAPILLI_CHECK(sec::is_secure_lan({false, false, "127.0.0.1"}));
}

LAPILLI_TEST("the LAN address prefers Wi-Fi, then the default route, then the only candidate") {
    const auto wired = address("eth0", "192.168.0.10");
    const auto wifi = address("Wi-Fi 2", "192.168.1.10");
    const auto vpn = address("tun0", "10.8.0.2");
    LAPILLI_CHECK_EQ(lan_of({wired, vpn, wifi}, "10.8.0.2"), std::string("192.168.1.10"));
    LAPILLI_CHECK_EQ(lan_of({vpn, wired}, "192.168.0.10"), std::string("192.168.0.10"));
    LAPILLI_CHECK_EQ(lan_of({vpn, wired}, "203.0.113.1"), std::string("none"));
    LAPILLI_CHECK_EQ(lan_of({wired}, ""), std::string("192.168.0.10"));
    LAPILLI_CHECK_EQ(lan_of({address("lo", "10.0.0.1", true), address("eth1", "203.0.113.5"), address("eth2", "169.254.0.1")}, ""), std::string("none"));
    LAPILLI_CHECK(!net::network_interfaces().empty());
}

LAPILLI_TEST("the LAN URL is cached for a minute") {
    std::int64_t now = 0;
    int calls = 0;
    net::LanBaseUrlOptions options;
    options.port = 17590;
    options.sources.interfaces = [&] {
        ++calls;
        return std::vector{address("wlan0", "192.168.0." + std::to_string(calls))};
    };
    options.now = [&] { return now; };
    net::LanBaseUrlResolver resolve(options);
    LAPILLI_CHECK_EQ(resolve().value_or(""), std::string("http://192.168.0.1:17590"));
    now = 59'999;
    LAPILLI_CHECK_EQ(resolve().value_or(""), std::string("http://192.168.0.1:17590"));
    now = 60'000;
    LAPILLI_CHECK_EQ(resolve().value_or(""), std::string("http://192.168.0.2:17590"));
}

LAPILLI_TEST("kiosk cookies expire after an hour and need TLS from another device") {
    std::int64_t now = 0;
    kiosk::Authorization authorization("shared", [&] { return now; });
    const auto token = request("GET", "/kiosk", {{"x-ostiarius-kiosk", "shared"}}, "10.0.0.2", true);
    const auto established = authorization.establish_browser_session(token);
    LAPILLI_CHECK(established.result == kiosk::SessionResult::established);
    const std::string cookie = established.set_cookie.substr(0, established.set_cookie.find(';'));
    LAPILLI_CHECK(authorization.is_authorized(request("GET", "/kiosk", {{"cookie", cookie}}, "10.0.0.2", true)));
    LAPILLI_CHECK(!authorization.is_authorized(request("GET", "/kiosk", {{"cookie", cookie}}, "10.0.0.2", false)));
    now = kiosk::Authorization::kSessionTtlMs;
    LAPILLI_CHECK(!authorization.is_authorized(request("GET", "/kiosk", {{"cookie", cookie}}, "10.0.0.2", true)));
    const auto plain = request("GET", "/kiosk", {{"x-ostiarius-kiosk", "shared"}}, "10.0.0.2", false);
    LAPILLI_CHECK(authorization.establish_browser_session(plain).result == kiosk::SessionResult::secure_transport_required);
    LAPILLI_CHECK(authorization.establish_browser_session(request("GET", "/kiosk")).result == kiosk::SessionResult::unauthorized);
    bool is_refused = false;
    try {
        kiosk::Authorization blank("  ");
    } catch (const std::invalid_argument&) {
        is_refused = true;
    }
    LAPILLI_CHECK(is_refused);
}

LAPILLI_TEST("identity sessions expire, and only touching extends them") {
    std::int64_t now = 0;
    kiosk::IdentitySessionStore sessions(60'000, [&] { return now; });
    const auto created = sessions.create();
    now = 59'999;
    LAPILLI_CHECK(sessions.get(created.session_id) != nullptr);
    LAPILLI_CHECK(sessions.touch(created.session_id));
    now = 119'998;
    LAPILLI_CHECK(sessions.get(created.session_id) != nullptr);
    now = 119'999;
    LAPILLI_CHECK(sessions.get(created.session_id) == nullptr);
    LAPILLI_CHECK(!sessions.touch(created.session_id));
    LAPILLI_CHECK(!sessions.issue(created.session_id));
}

LAPILLI_TEST("a handler failure hides its detail and still carries the defence headers") {
    TestApp test;
    const auto failed = test.app.run(request("GET", "/throws"));
    LAPILLI_CHECK_EQ(failed.status, 500);
    LAPILLI_CHECK_EQ(failed.body, std::string(R"({"error":"internal_error"})"));
    LAPILLI_CHECK(failed.has("content-security-policy"));
    const auto bad = test.app.run(request("GET", "/a\\b"));
    LAPILLI_CHECK_EQ(bad.status, 400);
    LAPILLI_CHECK(bad.has("x-frame-options"));
}

LAPILLI_TEST("the rate limit window reopens and a nonce expires") {
    TestApp test;
    const auto nonce_request = request("POST", "/api/lan/nonce", {}, "10.0.0.2");
    for (int i = 0; i < 30; ++i) LAPILLI_CHECK_EQ(test.app.run(nonce_request).status, 200);
    LAPILLI_CHECK_EQ(test.app.run(nonce_request).status, 429);
    test.now += 60'000;
    LAPILLI_CHECK_EQ(test.app.run(nonce_request).status, 200);
    const auto issued = lapilli::json::parse(test.app.run(request("POST", "/api/lan/nonce")).body).at("nonce").get<std::string>();
    test.now += sec::kRequestNonceTtlMs + 1;
    LAPILLI_CHECK_EQ(test.app.run(request("POST", "/identity/session", {{"x-ostiarius-nonce", issued}})).status, 409);
}

LAPILLI_TEST("another handler runs while one waits for an external service") {
    TestApp test;
    std::promise<void> entered;
    std::promise<void> finish;
    test.app.router().get("/waits", [&](server::Context&) {
        entered.set_value();
        const server::Turn::Release release(test.turn);
        finish.get_future().wait();
        return server::json_response({{"waited", true}});
    });
    auto waiting = std::async(std::launch::async, [&] { return test.app.run(request("GET", "/waits")).status; });
    entered.get_future().wait();
    LAPILLI_CHECK_EQ(test.app.run(request("GET", "/ok")).status, 200);
    finish.set_value();
    LAPILLI_CHECK_EQ(waiting.get(), 200);
}

LAPILLI_TEST("a periodic job repeats and stops at once") {
    std::atomic<int> count = 0;
    {
        const server::PeriodicJob job(1ms, [&] {
            if (++count == 1) throw std::runtime_error("the first run fails");
        });
        const server::PeriodicJob idle(24h, [] {});
        while (count < 3) std::this_thread::sleep_for(1ms);
    }
    const int stopped = count;
    std::this_thread::sleep_for(5ms);
    LAPILLI_CHECK_EQ(count.load(), stopped);
}

LAPILLI_TEST("the Portus server refuses before the body and answers over a real socket") {
    TestApp test;
    portus::LoopThread thread;
    auto http = server::make_portus_server(thread.loop(), test.app, nullptr);
    const int port = http->listen(0, "127.0.0.1");
    const std::string base = "http://127.0.0.1:" + std::to_string(port);
    LAPILLI_CHECK_EQ(portus::fetch(base + "/ok", {}).status, 421);
    portus::FetchRequest large;
    large.method = "POST";
    large.body = std::string(server::kDefaultBodyBytes + 1, 'x');
    LAPILLI_CHECK_EQ(portus::fetch(base + "/ok", large).status, 421);
    http->close();
}
