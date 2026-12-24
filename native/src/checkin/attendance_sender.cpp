// Domain: attendance-delivery
#include "checkin/attendance_sender.hpp"

#include "attestation/purpose_guard.hpp"
#include "lapilli/json.hpp"
#include "portus/url.hpp"

namespace ostiarius::checkin {

namespace {

using lapilli::Json;

constexpr int kTimeoutMs = 10'000;

AttendanceDelivery failed(std::string code) {
    AttendanceDelivery out;
    out.code = std::move(code);
    return out;
}

AttendanceDelivery read_recorded(const std::string& text) {
    const auto body = lapilli::json::try_parse(text);
    // JSON として読めなければ Node 版の response.json() は throw し、不通と同じ扱いになる。null も同じ。
    if (!body || body->is_null()) return failed("AEDILIS_UNREACHABLE");
    const auto member = [&](const char* key) { return body->is_object() && body->contains(key) ? (*body)[key] : Json(); };
    const Json id = member("attendanceId");
    const Json reservation = member("matchedReservation");
    const bool is_reservation = reservation.is_string() || (body->is_object() && body->contains("matchedReservation") && reservation.is_null());
    if (member("ok") != Json(true) || !id.is_string() || id.get<std::string>().empty() || !is_reservation) {
        return failed("AEDILIS_RESPONSE_INVALID");
    }
    AttendanceDelivery out;
    out.recorded = true;
    out.attendance_id = id.get<std::string>();
    if (reservation.is_string()) out.matched_reservation = reservation.get<std::string>();
    return out;
}

} // namespace

AttendanceSender make_attendance_sender(std::string aedilis_base_url, std::string token, server::Fetch fetch) {
    return [base = std::move(aedilis_base_url), token = std::move(token), fetch = std::move(fetch)](const std::string& attestation) {
        if (attestation::foreign_attestation_purpose(attestation, "attendance")) return failed("ATTESTATION_PURPOSE_NOT_ATTENDANCE");
        if (base.empty() || token.empty()) return failed("AEDILIS_NOT_CONFIGURED");
        portus::Url url;
        if (!portus::parse_url(base, url)) return failed("AEDILIS_UNREACHABLE");
        if ((url.scheme != "http" && url.scheme != "https") || !url.userinfo.empty()) return failed("AEDILIS_URL_INVALID");
        portus::FetchRequest request;
        request.method = "POST";
        request.headers = {{"authorization", "Bearer " + token}, {"content-type", "application/json"}};
        request.body = lapilli::json::stringify(Json{{"attestation", attestation}});
        request.timeout_ms = kTimeoutMs;
        try {
            const auto response = fetch(url.origin() + "/api/checkin/gateway-verify", request);
            if (!response.ok()) return failed("AEDILIS_HTTP_" + std::to_string(response.status));
            return read_recorded(response.body);
        } catch (const portus::FetchError&) {
            return failed("AEDILIS_UNREACHABLE");
        }
    };
}

} // namespace ostiarius::checkin
