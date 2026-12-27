// Domain: native-runtime
#include "server/router.hpp"

#include <stdexcept>

#include "lapilli/text.hpp"
#include "server/request_target.hpp"

namespace ostiarius::server {

const std::string& Context::param(std::string_view name) const {
    const auto it = params.find(name);
    if (it == params.end()) throw std::logic_error("unknown route parameter: " + std::string(name));
    return it->second;
}

void Router::add(std::string method, std::string_view pattern, Handler handler) {
    routes_.push_back({std::move(method), lapilli::text::split(pattern, '/'), std::move(handler)});
}

const Handler* Router::match(std::string_view method, std::string_view path,
                             std::map<std::string, std::string, std::less<>>& params) const {
    const std::string_view wanted = method == "HEAD" ? std::string_view("GET") : method;
    const auto segments = lapilli::text::split(path, '/');
    for (const auto& route : routes_) {
        if (route.method != wanted || route.segments.size() != segments.size()) continue;
        std::map<std::string, std::string, std::less<>> found;
        bool is_match = true;
        for (std::size_t i = 0; i < segments.size() && is_match; ++i) {
            const auto& expected = route.segments[i];
            if (!expected.empty() && expected.front() == ':') {
                is_match = !segments[i].empty();
                if (is_match) found.insert_or_assign(expected.substr(1), decode_component(segments[i]));
            } else {
                is_match = expected == segments[i];
            }
        }
        if (!is_match) continue;
        params = std::move(found);
        return &route.handler;
    }
    return nullptr;
}

} // namespace ostiarius::server
