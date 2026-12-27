// Domain: mobile-checkin-fallback
#include "routes/mobile_checkin_routes.hpp"

#include <memory>

#include "lapilli/text.hpp"
#include "qr/qr_code.hpp"
#include "routes/checkin_chains.hpp"
#include "server/web_assets.hpp"

namespace ostiarius::routes {

using lapilli::Json;
using server::Context;
using server::error_response;
using server::json_response;
using server::Response;

namespace {

using LoginResult = std::variant<checkin::LoginAttested, checkin::LoginRefused>;
using Deps = std::shared_ptr<const MobileCheckinRouteDeps>;

std::string escape_html(std::string_view text) {
    std::string out;
    for (const char c : text) {
        switch (c) {
        case '&': out += "&amp;"; break;
        case '<': out += "&lt;"; break;
        case '>': out += "&gt;"; break;
        case '"': out += "&quot;"; break;
        case '\'': out += "&#39;"; break;
        default: out.push_back(c);
        }
    }
    return out;
}

std::string render_page(const MobileCheckinRouteDeps& deps, const std::string& nonce) {
    const bool has_form = !deps.aedilis_base_url.empty() && deps.password_checkin_enabled;
    const std::string wifi = deps.wifi_ssid.empty()
                                 ? std::string()
                                 : server::fill_template(server::web_mobile_checkin_wifi_html(), {{"wifi_ssid", escape_html(deps.wifi_ssid)}});
    const std::string script =
        has_form ? server::fill_template(server::web_mobile_checkin_script_html(), {{"script_nonce", nonce}}) : std::string();
    return server::fill_template(server::web_mobile_checkin_html(),
                                 {{"wifi_section", wifi},
                                  {"form_section", has_form ? server::web_mobile_checkin_form_html() : server::web_mobile_checkin_closed_html()},
                                  {"script_section", script}});
}

Response attested_response(const MobileCheckinRouteDeps& deps, const LoginResult& result) {
    if (const auto* refused = std::get_if<checkin::LoginRefused>(&result)) return error_response(refused->message, 401);
    const auto& attested = std::get<checkin::LoginAttested>(result);
    const auto attendance = deps.send_attendance(attested.attestation);
    return json_response(Json{{"profile", public_profile(attested.profile)}, {"attendance", attendance.to_json()}},
                         attendance.recorded ? 200 : 502);
}

/** `authorization: Bearer <token>`。形が違えば空。 */
std::string bearer_token(const server::Request& request) {
    const std::string header = request.header("authorization").value_or("");
    constexpr std::string_view kScheme = "bearer";
    if (header.size() <= kScheme.size() || !lapilli::text::ascii_iequals(std::string_view(header).substr(0, kScheme.size()), kScheme)) return {};
    const std::string rest = header.substr(kScheme.size());
    const std::string token = lapilli::text::js_trim(rest);
    return lapilli::text::js_trim_start(rest).size() == rest.size() ? std::string() : token;
}

Response session_checkin(const MobileCheckinRouteDeps& deps, Context& context) {
    const auto body = server::json_body(context.request);
    std::string token = bearer_token(context.request);
    if (token.empty()) token = lapilli::text::js_trim(server::string_field(body, "accessToken").value_or(""));
    if (deps.chains && chain::ScreenChains::is_chain_request(body)) {
        // 見出しの token も本文と同じ所に入れ、チェーンの側は一つの形だけを読む。
        Json fields = *body;
        fields["accessToken"] = token;
        return deps.chains->start(kSessionCheckinOperation, lapilli::json::stringify(fields),
                                  chain::owner_of_chain_key(context.request.header(chain::kChainKeyHeader)));
    }
    if (token.empty()) return error_response("accessToken is required", 400);
    return attested_response(deps, checkin::token_and_attest(deps.login, token));
}

} // namespace

Json public_profile(const std::optional<checkin::VantanUserProfile>& profile) {
    if (!profile) return nullptr;
    return Json{{"departmentName", profile->department_name}, {"grade", profile->grade}};
}

void add_mobile_checkin_routes(server::Router& router, MobileCheckinRouteDeps values) {
    const Deps deps = std::make_shared<const MobileCheckinRouteDeps>(std::move(values));
    router.get("/mobile-checkin", [deps](Context& context) { return server::html_response(render_page(*deps, context.script_nonce)); });
    router.get("/mobile-checkin/wifi-qr.png", [deps](Context&) {
        if (deps->wifi_ssid.empty()) return json_response(Json{{"error", "not_found"}, {"code", "wifi 未構成"}}, 404);
        Response out;
        out.body = qr::to_png(qr::encode(checkin::wifi_qr_payload(deps->wifi_ssid, deps->wifi_password)));
        return out.set("content-type", "image/png");
    });
    if (deps->password_checkin_enabled) {
        router.post("/checkin/mobile-login", [deps](Context& context) {
            const auto body = server::json_body(context.request);
            const auto email = server::string_field(body, "email");
            const auto password = server::string_field(body, "password");
            if (!email || email->empty() || !password || password->empty()) {
                return error_response("メールアドレスとパスワードを入力してください。", 400);
            }
            return attested_response(*deps, checkin::login_and_attest(deps->login, *email, *password));
        });
    }
    if (deps->session_checkin_enabled) {
        router.post("/checkin/session", [deps](Context& context) { return session_checkin(*deps, context); });
    }
}

} // namespace ostiarius::routes
