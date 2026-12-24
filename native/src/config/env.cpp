// Domain: gateway-bootstrap
#include "config/env.hpp"

#include <algorithm>

#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#else
#include <cstdlib>
#endif

namespace ostiarius::config {

namespace {

#ifdef _WIN32
// Windows は UTF-16 の環境ブロックから読み、UTF-8 にする (Node の process.env と同じ値になる)。
std::wstring widen(std::string_view text) {
    if (text.empty()) return {};
    const int size = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    std::wstring out(static_cast<std::size_t>(size > 0 ? size : 0), L'\0');
    if (size > 0) MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), size);
    return out;
}

std::string narrow(std::wstring_view text) {
    if (text.empty()) return {};
    const int size =
        WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<std::size_t>(size > 0 ? size : 0), '\0');
    if (size > 0)
        WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), size, nullptr, nullptr);
    return out;
}

std::optional<std::string> read_env(std::string_view name) {
    const std::wstring wide_name = widen(name);
    const DWORD size = GetEnvironmentVariableW(wide_name.c_str(), nullptr, 0);
    if (size == 0) {
        if (GetLastError() == ERROR_ENVVAR_NOT_FOUND) return std::nullopt;
        return std::string();
    }
    std::wstring value(size, L'\0');
    const DWORD written = GetEnvironmentVariableW(wide_name.c_str(), value.data(), size);
    value.resize(written);
    return narrow(value);
}

/** main の argv は ANSI コードページなので、UTF-16 の元の文字列から分け直す。 */
std::vector<std::string> read_args(int, char**) {
    int count = 0;
    wchar_t** items = CommandLineToArgvW(GetCommandLineW(), &count);
    std::vector<std::string> out;
    for (int i = 1; items && i < count; ++i) out.push_back(narrow(items[i]));
    LocalFree(items);
    return out;
}
#else
std::optional<std::string> read_env(std::string_view name) {
    const std::string key(name);
    const char* value = std::getenv(key.c_str()); // NOLINT(concurrency-mt-unsafe): 起動時の読み取りだけで、環境変数を書き換える処理は無い (§C9.4)
    if (!value) return std::nullopt;
    return std::string(value);
}

std::vector<std::string> read_args(int argc, char** argv) { return {argv + std::min(argc, 1), argv + argc}; }
#endif

} // namespace

Env process_env() { return [](std::string_view name) { return read_env(name); }; }

std::vector<std::string> process_args(int argc, char** argv) { return read_args(argc, argv); }

Env env_from_map(std::map<std::string, std::string, std::less<>> values) {
    return [values = std::move(values)](std::string_view name) -> std::optional<std::string> {
        const auto it = values.find(name);
        if (it == values.end()) return std::nullopt;
        return it->second;
    };
}

} // namespace ostiarius::config
