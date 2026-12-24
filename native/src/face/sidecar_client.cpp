// Domain: face-verification
#include "face/sidecar_client.hpp"

#include <bit>
#include <cstring>

#include "face/local_key.hpp"
#include "lapilli/crypto.hpp"
#include "server/message.hpp"
#include "webauthn/base64.hpp"

namespace ostiarius::face {

namespace {

using lapilli::Json;
using MaybeJson = std::optional<Json>;

double number_field(const MaybeJson& object, std::string_view key) {
    const auto* value = server::field(object, key);
    return value && value->is_number() ? lapilli::json::js_number_value(*value) : 0;
}

bool is_true(const MaybeJson& object, std::string_view key) {
    const auto* value = server::field(object, key);
    return value && *value == Json(true);
}

MaybeJson object_field(const MaybeJson& object, std::string_view key) {
    const auto* value = server::field(object, key);
    return value && value->is_object() ? MaybeJson(*value) : std::nullopt;
}

SidecarFace read_face(const Json& item) {
    const MaybeJson face(item);
    const auto quality = object_field(face, "quality");
    if (!quality) throw SidecarError("sidecar の応答に quality がありません");
    SidecarFace out;
    out.passes_quality = is_true(quality, "pass");
    if (const auto* fail = server::field(quality, "fail"); fail && fail->is_array() && !fail->empty() && fail->front().is_string()) {
        out.quality_hint = fail->front().get<std::string>();
    }
    out.liveness = number_field(face, "liveness");
    out.embedding = server::string_field(face, "embedding");
    const auto shapes = object_field(face, "blendshapes");
    out.signals.eye_blink_left = number_field(shapes, "eyeBlinkLeft");
    out.signals.eye_blink_right = number_field(shapes, "eyeBlinkRight");
    const auto pose = object_field(face, "pose");
    out.signals.yaw = number_field(pose, "yaw");
    out.signals.pitch = number_field(pose, "pitch");
    return out;
}

/** 画像の中に現れない区切り (122 bit の乱数)。 */
std::string new_boundary() { return "----ostiarius" + lapilli::crypto::random_hex(16); }

} // namespace

SidecarHealth SidecarClient::health() const {
    try {
        portus::FetchRequest request;
        request.timeout_ms = server::kHealthTimeoutMs;
        const auto response = fetch_(base_url_ + "/v1/health", request);
        if (!response.ok()) return {};
        const auto body = lapilli::json::try_parse(response.body);
        return {is_true(body, "ok"), server::string_field(body, "modelId").value_or("")};
    } catch (const portus::FetchError&) {
        return {};
    }
}

std::optional<SidecarFace> SidecarClient::analyze(std::string_view frame, std::string_view want) const {
    const std::string boundary = new_boundary();
    portus::FetchRequest request;
    request.timeout_ms = server::kScreenTimeoutMs;
    request.method = "POST";
    request.headers = {{"content-type", "multipart/form-data; boundary=" + boundary}};
    request.body.reserve(frame.size() + 512);
    request.body += "--" + boundary + "\r\nContent-Disposition: form-data; name=\"image\"; filename=\"frame.jpg\"\r\n"
                    "Content-Type: application/octet-stream\r\n\r\n";
    request.body += frame;
    request.body += "\r\n--" + boundary + "\r\nContent-Disposition: form-data; name=\"want\"\r\n\r\n";
    request.body += want;
    request.body += "\r\n--" + boundary + "--\r\n";
    const auto response = fetch_(base_url_ + "/v1/analyze", request);
    if (!response.ok()) throw SidecarError("sidecar HTTP " + std::to_string(response.status));
    const auto body = lapilli::json::try_parse(response.body);
    if (!body || body->is_null()) throw SidecarError("sidecar の応答が JSON ではありません");
    const auto* faces = server::field(body, "faces");
    if (!faces || !faces->is_array() || faces->empty() || faces->front().is_null()) return std::nullopt;
    return read_face(faces->front());
}

SidecarEmbedding SidecarClient::embed(std::string_view image) const {
    portus::FetchRequest request;
    request.timeout_ms = server::kScreenTimeoutMs;
    request.method = "POST";
    request.headers = {{"content-type", "application/json"}};
    request.body = lapilli::json::stringify(Json{{"images", Json::array({lapilli::crypto::base64_encode(image)})}});
    const auto response = fetch_(base_url_ + "/v1/embed-batch", request);
    if (!response.ok()) throw SidecarError("sidecar HTTP " + std::to_string(response.status));
    const auto body = lapilli::json::try_parse(response.body);
    const auto* embeddings = server::field(body, "embeddings");
    const auto* qualities = server::field(body, "qualities");
    if (!embeddings || !embeddings->is_array() || !qualities || !qualities->is_array()) throw SidecarError("sidecar の応答の形が違います");
    SidecarEmbedding out;
    if (!embeddings->empty() && embeddings->front().is_string()) out.embedding = embeddings->front().get<std::string>();
    if (!qualities->empty()) out.passes_quality = is_true(qualities->front(), "pass");
    return out;
}

std::optional<std::vector<float>> decode_face_embedding(const std::optional<std::string>& base64) {
    static_assert(std::endian::native == std::endian::little, "sidecar の float32 は little endian");
    if (!base64 || base64->empty()) return std::nullopt;
    const std::string bytes = webauthn::node_base64_decode(*base64);
    if (bytes.size() != kTemplateDimension * sizeof(float)) return std::nullopt;
    std::vector<float> out(kTemplateDimension);
    std::memcpy(out.data(), bytes.data(), bytes.size());
    return out;
}

} // namespace ostiarius::face
