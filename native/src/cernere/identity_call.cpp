// Domain: cernere-integration
#include "cernere/identity_call.hpp"

#include <stdexcept>

#include "portus/url.hpp"
#include "server/url_encode.hpp"

namespace ostiarius::cernere {

namespace {

using lapilli::Json;

std::string origin_of(const std::string& base_url) {
    portus::Url base;
    if (!portus::parse_url(base_url, base)) throw std::runtime_error("Invalid URL");
    return base.origin();
}

std::string query_of(const Json& payload) {
    std::string out;
    for (const auto& [name, value] : payload.items()) {
        out += (out.empty() ? '?' : '&') + name + "=" + server::encode_uri_component(value.get<std::string>());
    }
    return out;
}

std::string url_of(const std::string& base_url, IdentityCommand command, const Json& payload) {
    switch (command) {
    case IdentityCommand::roster: return origin_of(base_url) + "/api/identity/roster" + query_of(payload);
    // 今の口は施設を受け取らない (spec/interface/cernere-passkey-export.md)。
    case IdentityCommand::passkey_export: return base_url + "/api/auth/passkey/export";
    case IdentityCommand::face_consents: return origin_of(base_url) + "/api/identity/face-consents" + query_of(payload);
    case IdentityCommand::face_revocations: return origin_of(base_url) + "/api/identity/face-revocations" + query_of(payload);
    case IdentityCommand::revoke_face_consent: break;
    }
    return base_url + "/api/identity/face-consent/revoke";
}

} // namespace

IdentityCall identity_over_http(std::string base_url, ServiceTokenProvider service_token, server::Fetch fetch) {
    return [base_url = std::move(base_url), service_token = std::move(service_token), fetch = std::move(fetch)](
               IdentityCommand command, const Json& payload, std::optional<std::chrono::milliseconds> timeout) -> IdentityAnswer {
        const auto url = url_of(base_url, command, payload);
        const bool is_write = command == IdentityCommand::revoke_face_consent;
        portus::FetchRequest request;
        if (timeout) request.timeout_ms = static_cast<int>(timeout->count());
        request.headers = {{"authorization", "Bearer " + service_token()}};
        if (is_write) {
            request.method = "POST";
            request.headers.emplace_back("content-type", "application/json");
            request.body = lapilli::json::stringify(payload);
        }
        const auto response = fetch(url, request);
        if (!response.ok()) return {std::nullopt, "HTTP " + std::to_string(response.status), response.status == 404};
        auto body = lapilli::json::try_parse(response.body);
        // 撤回は、答えの中身を使わない。
        if (!body && !is_write) throw std::runtime_error("応答が JSON ではありません");
        return {body ? std::move(*body) : Json(nullptr), {}, false};
    };
}

} // namespace ostiarius::cernere
