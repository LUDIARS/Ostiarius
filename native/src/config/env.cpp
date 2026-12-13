#include "config/env.hpp"

#include <cstdlib>

namespace ostiarius::config {

Env process_env() {
    return [](std::string_view name) -> std::optional<std::string> {
        const std::string key(name);
        const char* value = std::getenv(key.c_str()); // NOLINT(concurrency-mt-unsafe): 起動時の読み取りだけ
        if (!value) return std::nullopt;
        return std::string(value);
    };
}

Env env_from_map(std::map<std::string, std::string, std::less<>> values) {
    return [values = std::move(values)](std::string_view name) -> std::optional<std::string> {
        const auto it = values.find(name);
        if (it == values.end()) return std::nullopt;
        return it->second;
    };
}

} // namespace ostiarius::config
