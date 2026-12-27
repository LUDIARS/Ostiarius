// Domain: native-runtime
#include "server/message.hpp"

#include <algorithm>

namespace ostiarius::server {

namespace {

auto find_header(HeaderList& headers, std::string_view name) {
    return std::find_if(headers.begin(), headers.end(), [&](const auto& item) { return item.first == name; });
}

Response typed(std::string body, int status, std::string_view content_type) {
    Response out;
    out.status = status;
    out.headers.emplace_back("content-type", content_type);
    out.body = std::move(body);
    return out;
}

} // namespace

Response& Response::set(std::string_view name, std::string value) {
    const auto it = find_header(headers, name);
    if (it != headers.end()) it->second = std::move(value);
    else headers.emplace_back(std::string(name), std::move(value));
    return *this;
}

Response& Response::append(std::string_view name, std::string value) {
    const auto it = name == "set-cookie" ? headers.end() : find_header(headers, name);
    if (it != headers.end()) it->second += ", " + value;
    else headers.emplace_back(std::string(name), std::move(value));
    return *this;
}

bool Response::has(std::string_view name) const { return header(name).has_value(); }

std::optional<std::string> Response::header(std::string_view name) const {
    for (const auto& [key, value] : headers) {
        if (key == name) return value;
    }
    return std::nullopt;
}

Response json_response(const lapilli::Json& body, int status) {
    return typed(lapilli::json::stringify(body), status, "application/json");
}

Response error_response(std::string_view code, int status) {
    return json_response(lapilli::Json{{"error", code}}, status);
}

Response text_response(std::string body, int status) { return typed(std::move(body), status, "text/plain; charset=UTF-8"); }

Response html_response(std::string body, int status) { return typed(std::move(body), status, "text/html; charset=UTF-8"); }

std::optional<lapilli::Json> json_body(const Request& request) { return lapilli::json::try_parse(request.body); }

const lapilli::Json* field(const lapilli::Json& object, std::string_view key) {
    if (!object.is_object()) return nullptr;
    const auto it = object.find(key);
    return it == object.end() ? nullptr : &*it;
}

const lapilli::Json* field(const std::optional<lapilli::Json>& object, std::string_view key) {
    return object ? field(*object, key) : nullptr;
}

std::optional<std::string> string_field(const std::optional<lapilli::Json>& object, std::string_view key) {
    const auto* value = field(object, key);
    if (value == nullptr || !value->is_string()) return std::nullopt;
    return value->get<std::string>();
}

} // namespace ostiarius::server
