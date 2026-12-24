// Domain: attendance-delivery
#include "checkin/attendance_outbox.hpp"

#include "attestation/purpose_guard.hpp"
#include "server/message.hpp"

namespace ostiarius::checkin {

namespace {

bool is_attendance_payload(const std::string& payload) {
    const auto attestation = server::string_field(lapilli::json::try_parse(payload), "attestation");
    return attestation && !attestation::foreign_attestation_purpose(*attestation, "attendance");
}

bool resend(const std::string& url, const std::string& token, const std::string& payload, const server::Fetch& fetch) {
    portus::FetchRequest request;
    request.timeout_ms = server::kSyncTimeoutMs;
    request.method = "POST";
    request.headers = {{"authorization", "Bearer " + token}, {"content-type", "application/json"}};
    request.body = payload;
    try {
        return fetch(url, request).ok();
    } catch (const portus::FetchError&) {
        return false;
    }
}

} // namespace

bool deliver_attestation(store::Store& db, const AttendanceSender& send, const std::string& attestation) {
    if (attestation::foreign_attestation_purpose(attestation, "attendance")) return false;
    if (send(attestation).recorded) return true;
    db.enqueue_outbox(std::string(kAttestationTarget), lapilli::json::stringify(lapilli::Json{{"attestation", attestation}}));
    return false;
}

void retry_attendance_outbox(store::Store& db, const std::string& aedilis_base_url, const std::string& token, const server::Fetch& fetch) {
    for (const auto& row : db.list_due_outbox()) {
        if (row.target != kAttestationTarget) continue;
        if (!is_attendance_payload(row.payload) || resend(aedilis_base_url + "/api/checkin/gateway-verify", token, row.payload, fetch)) {
            db.acknowledge_outbox(row.id);
        } else {
            db.defer_outbox(row);
        }
    }
}

} // namespace ostiarius::checkin
