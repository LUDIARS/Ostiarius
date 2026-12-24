// Domain: gateway-bootstrap
// ostiarius-native: Ostiarius の C++ 版。
//   serve     環境変数の設定で待ち受ける (Node 版の server/index.ts)
//   tls       issue / renew: LAN 用の証明書を DNS-01 で取る (Node 版の server/acme/cli.ts)
//   version   依存 (OpenSSL・SQLite・Lapilli) がリンクされ、動くことを JSON で示す
#include <chrono>
#include <filesystem>
#include <iostream>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <sqlite3.h>

#include "acme/cli.hpp"
#include "config/config.hpp"
#include "config/env.hpp"
#include "lapilli/json.hpp"
#include "portus/event_loop.hpp"
#include "portus/stop_signal.hpp"
#include "server/service.hpp"

namespace {

int run_version() {
    EVP_PKEY* key = EVP_PKEY_Q_keygen(nullptr, nullptr, "ED25519");
    const bool ed25519 = key != nullptr;
    EVP_PKEY_free(key);
    lapilli::Json out = lapilli::Json::object();
    out["ostiarius_native"] = "0.1.0";
    out["openssl"] = OpenSSL_version(OPENSSL_VERSION_STRING);
    out["sqlite"] = sqlite3_libversion();
    out["ed25519"] = ed25519;
    std::cout << lapilli::json::stringify(out) << "\n";
    return ed25519 ? 0 : 1;
}

void write_line(const std::string& line) {
    static std::mutex mutex;
    const std::lock_guard lock(mutex);
    std::cout << line << std::endl;
}

int run_server() {
    const auto env = ostiarius::config::process_env();
    ostiarius::server::Service service(ostiarius::config::load_config(env, std::filesystem::current_path() / "data"), env, write_line);
    portus::EventLoop loop;
    const portus::StopSignal signal(loop, [&](portus::StopReason) { service.stop([&] { loop.stop(); }); });
    service.listen(loop);
    loop.run();
    return 0;
}

int run_tls(const std::vector<std::string>& args) {
    const ostiarius::acme::Io io{[](const std::string& url, const portus::FetchRequest& request) { return portus::fetch(url, request); },
                                 ostiarius::net::make_dns_query(),
                                 [](std::int64_t ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); },
                                 ostiarius::http_security::system_now_ms,
                                 [](const std::string& line) { std::cerr << line << "\n"; }};
    std::cout << ostiarius::acme::run_cli(args, ostiarius::config::process_env(), io) << "\n";
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    const auto args = ostiarius::config::process_args(argc, argv);
    const std::string_view command = args.empty() ? std::string_view() : std::string_view(args.front());
    try {
        if (command == "version") return run_version();
        if (command == "serve") return run_server();
        if (command == "tls") return run_tls({args.begin() + 1, args.end()});
    } catch (const std::exception& error) {
        std::cerr << error.what() << "\n";
        return 1;
    }
    std::cerr << "usage: ostiarius-native serve | tls issue | tls renew | version\n";
    return 2;
}
