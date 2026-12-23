#include "face/sidecar_client.hpp"

#include "server/message.hpp"

namespace ostiarius::face {

SidecarHealth SidecarClient::health() const {
    try {
        const auto response = fetch_(base_url_ + "/v1/health", {});
        if (!response.ok()) return {};
        const auto body = lapilli::json::try_parse(response.body);
        const auto* ok = server::field(body, "ok");
        return {ok && *ok == lapilli::Json(true), server::string_field(body, "modelId").value_or("")};
    } catch (const portus::FetchError&) {
        return {};
    }
}

} // namespace ostiarius::face
