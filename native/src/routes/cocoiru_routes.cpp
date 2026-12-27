// Domain: cocoiru-scoped-session
#include "routes/cocoiru_routes.hpp"

#include <algorithm>

#include "lapilli/crypto.hpp"
#include "lapilli/text.hpp"

namespace ostiarius::routes {

using cocoiru::SessionError;
using lapilli::Json;
using server::Context;
using server::error_response;
using server::json_response;
using server::Request;
using server::Response;

namespace {

constexpr std::size_t kMaxBodyBytes = 4096;

std::optional<std::string> native_bearer(const Request& request) {
    constexpr std::string_view kScheme = "Bearer ";
    const auto value = request.header("authorization").value_or("");
    if (!value.starts_with(kScheme) || !cocoiru::is_opaque(std::string_view(value).substr(kScheme.size()))) return std::nullopt;
    return value.substr(kScheme.size());
}

bool has_json_type(const Request& request) {
    const auto type = request.header("content-type").value_or("");
    return lapilli::text::ascii_lower(lapilli::text::js_trim(std::string_view(type).substr(0, type.find(';')))) == "application/json";
}

/** 3 つの経路に共通の検査。通れば nullopt。 */
std::optional<Response> refuse(const CocoiruRouteDeps& deps, Context& context) {
    const auto origin = context.request.header("origin");
    if (origin && *origin != deps.public_origin) return error_response("invalid_native_origin", 403);
    if (!context.query.empty()) return error_response("native_query_not_supported", 400);
    if (context.request.body.size() > kMaxBodyBytes) return error_response("native_body_too_large", 413);
    return std::nullopt;
}

/** 要求が続いている間だけ偽。 */
cocoiru::IsAborted aborted(const Request& request) {
    return [&request] { return request.is_disconnected(); };
}

Response exchange(const CocoiruRouteDeps& deps, Context& context) {
    const auto& request = context.request;
    if (!deps.is_on_venue_lan(request)) return error_response("same_lan_required", 403);
    if (!has_json_type(request)) return error_response("json_required", 415);
    const auto input = server::json_body(request);
    if (!input) return error_response("invalid_json", 400);
    if (!input->is_object()) return error_response("invalid_native_exchange", 400);
    const auto code = server::string_field(input, "code");
    const auto verifier = server::string_field(input, "code_verifier");
    const bool has_only_known_keys = std::all_of(input->items().begin(), input->items().end(),
                                                 [](const auto& entry) { return entry.key() == "code" || entry.key() == "code_verifier"; });
    if (!has_only_known_keys || !code || !cocoiru::is_opaque(*code) || !verifier || !cocoiru::is_code_verifier(*verifier)) {
        return error_response("code_and_s256_verifier_required", 400);
    }
    const auto previous = native_bearer(request);
    if (!request.header("authorization").value_or("").empty() && !previous) return error_response("native_session_required", 401);
    const auto created = deps.sessions.create(*code, *verifier, aborted(request), previous);
    if (!deps.is_on_venue_lan(request)) {
        deps.sessions.revoke(created.token);
        throw SessionError(403, "same_lan_required");
    }
    return json_response(Json{{"sessionToken", created.token}, {"expiresAt", created.expires_at}});
}

Response logout(const CocoiruRouteDeps& deps, Context& context) {
    const auto token = native_bearer(context.request);
    if (!token) return error_response("native_session_required", 401);
    deps.sessions.revoke(*token);
    return json_response(Json{{"ok", true}});
}

/** 出席の証明に署名し、監査に残す。直前と直後の両方で、セッションと接続がまだ有効なことを確かめる。 */
std::string issue_attestation(const CocoiruRouteDeps& deps, const std::string& user_id, const std::function<void()>& require_current) {
    require_current();
    attestation::SignableAttestation payload;
    payload.sub = user_id;
    payload.placeId = deps.facility_id;
    payload.lanId = deps.lan_id;
    payload.nonce = lapilli::crypto::base64url_encode(lapilli::crypto::random_bytes(32));
    payload.issuedAt = deps.db.now();
    payload.method = "session";
    payload.assurance = "low";
    payload.purpose = "attendance";
    auto token = attestation::sign_attestation(payload, deps.private_key);
    require_current();
    deps.db.record_verification_issued("session", user_id, std::nullopt);
    deps.challenges.sweep();
    deps.challenges.put(payload.nonce);
    return token;
}

/** 返すのは証明だけで、出席の記録ではない。GLAB が本人・署名・期限・nonce を確かめる。 */
Response attest(const CocoiruRouteDeps& deps, Context& context) {
    const auto& request = context.request;
    if (!deps.is_on_venue_lan(request)) return error_response("same_lan_required", 403);
    const auto token = native_bearer(request);
    if (!token) return error_response("native_session_required", 401);
    if (!has_json_type(request)) return error_response("json_required", 415);
    const auto input = server::json_body(request);
    if (!input) return error_response("invalid_json", 400);
    if (!input->is_object() || !input->empty()) return error_response("empty_attendance_request_required", 400);
    const auto authorize = [&] {
        if (!deps.is_on_venue_lan(request)) throw SessionError(403, "same_lan_required");
        if (request.is_disconnected()) throw SessionError(408, "native_request_ended");
        return true;
    };
    const cernere::ServiceOperation operation{"attendance.cocoiru.attest",
                                              "facility:" + deps.facility_id + ":lan:" + deps.lan_id + ":attendance", request.body};
    const auto attestation = deps.sessions.run(*token, operation, aborted(request), authorize,
                                               [&](const std::string& user_id, const std::function<bool()>& is_current) {
                                                   return issue_attestation(deps, user_id, [&] {
                                                       authorize();
                                                       if (!is_current()) throw SessionError(401, "native_session_ended");
                                                   });
                                               });
    return json_response(Json{{"attestation", attestation}});
}

Response failure(std::string_view code, int status) { return json_response(Json{{"error", code}, {"retryable", false}}, status); }

/** 失敗を固定の応答へ写す。結果が分からないものは 503 にし、再試行を勧めない。 */
template <typename Handle>
Response guarded(const CocoiruRouteDeps& deps, Context& context, Handle handle) {
    try {
        if (auto refused = refuse(deps, context)) return std::move(*refused);
        return handle(deps, context);
    } catch (const SessionError& error) {
        return failure(error.what(), error.status);
    } catch (const cernere::AuthorityError& error) {
        if (error.status < 500) return failure("native_authority_denied", 401);
        return failure("native_attendance_result_unconfirmed", 503);
    } catch (const std::exception&) {
        return failure("native_attendance_result_unconfirmed", 503);
    }
}

} // namespace

void add_cocoiru_routes(server::Router& router, const CocoiruRouteDeps& deps) {
    const auto add = [&](const char* path, auto handle) {
        router.post(path, [deps, handle](Context& context) { return guarded(deps, context, handle).set("cache-control", "private, no-store"); });
    };
    add("/checkin/cocoiru", attest);
    add("/api/auth/native/exchange", exchange);
    add("/api/auth/native/logout", logout);
}

} // namespace ostiarius::routes
