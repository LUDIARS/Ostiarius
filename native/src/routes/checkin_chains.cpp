// Domain: checkin-verification
#include "routes/checkin_chains.hpp"

#include <cmath>
#include <thread>
#include <utility>

#include "routes/mobile_checkin_routes.hpp"

namespace ostiarius::routes {

using chain::ChainRun;
using lapilli::Json;
using portus::ChainError;
using portus::UnitEffect;

namespace {

/** Aedilis の 10 秒に 2 秒を足した。 */
constexpr std::int64_t kPasskeyTimeoutMs = 12'000;
/** 本人の確かめ・プロフィール・Aedilis の待ちを足し、2 秒を足した。 */
constexpr std::int64_t kSessionTimeoutMs = 30'000;

portus::ChainOperation declaration(std::uint16_t operation, const char* name, std::int64_t timeout_ms, std::size_t units) {
    portus::ChainOperation out;
    out.operation = operation;
    out.root_name = name;
    out.timeout_ms = timeout_ms;
    out.durable = true;
    out.required_units = units;
    out.required_depth = 2;
    return out;
}

Json verified_by(const char* method, const char* assurance) { return Json{{"method", method}, {"assurance", assurance}}; }

struct RecordProblem {
    portus::ChainProblem problem;
    UnitEffect effect = UnitEffect::none;
};

/** 答えが無いか読めないときと 5xx は、Aedilis が記録した後かもしれない。 */
RecordProblem record_problem(const std::string& code) {
    constexpr std::string_view kHttp = "AEDILIS_HTTP_";
    if (code == "AEDILIS_NOT_CONFIGURED" || code == "AEDILIS_URL_INVALID") return {{"attendance-not-configured", false, std::nullopt}, UnitEffect::none};
    const bool is_answered = code.starts_with(kHttp) && !code.substr(kHttp.size()).starts_with("5");
    if (is_answered || code == "ATTESTATION_PURPOSE_NOT_ATTENDANCE") return {{"attendance-refused", false, std::nullopt}, UnitEffect::none};
    return {{"attendance-unreachable", true, std::nullopt}, UnitEffect::unknown};
}

/** 出席を送り、段の終わりを記録する。戻るのは記録できたときだけ。 */
Json record_attendance(ChainRun& run, const std::string& step, const std::optional<checkin::AttendanceDelivery>& delivery) {
    if (!delivery) run.fail(step, {"attendance-not-configured", false, std::nullopt}, UnitEffect::none);
    if (!delivery->recorded) {
        const auto [problem, effect] = record_problem(delivery->code);
        run.fail(step, problem, effect);
    }
    run.done(step, UnitEffect::committed,
             Json{{"attendanceId", delivery->attendance_id}, {"matchedReservation", delivery->matched_reservation ? Json(*delivery->matched_reservation) : Json(nullptr)}});
    return delivery->to_json();
}

/** 確認表示の値。チェーンには小数を載せられないので、整数でない学年は出さない。 */
Json profile_value(const std::optional<checkin::VantanUserProfile>& profile) {
    auto out = public_profile(profile);
    if (!profile) return out;
    constexpr double kMaxGrade = 100;
    const bool is_plain = profile->grade >= 0 && profile->grade <= kMaxGrade && std::trunc(profile->grade) == profile->grade;
    out["grade"] = is_plain ? Json(static_cast<std::int64_t>(profile->grade)) : Json(nullptr);
    return out;
}

/** 今の口の error を、段の失敗の理由にする ("challenge_expired" → "challenge-expired")。 */
std::string kind_of(const checkin::JsonResponse& rejected) {
    auto out = server::string_field(rejected.body, "error").value_or("assertion-failed");
    for (auto& c : out) {
        if (c == '_') c = '-';
    }
    return out;
}

} // namespace

void add_passkey_checkin_chain(chain::ScreenChains& chains, checkin::PasskeyCheckinService& passkey) {
    chain::ScreenChain out;
    out.declaration = declaration(kPasskeyFinishOperation, "passkey-finish", kPasskeyTimeoutMs, 3);
    out.check = [](const std::string&, const Json& fields) -> std::optional<ChainError> {
        const auto* response = server::field(fields, "response");
        if (!response || !server::string_field(*response, "id")) return ChainError::invalid_argument;
        return std::nullopt; // 署名は段で確かめる。challenge を使い切るので、出し直しにも同じ答えを返せるように
    };
    out.work = [&passkey](ChainRun& run, const std::string&, const Json& fields) {
        const auto verify = run.add("verify");
        const auto record = run.add("record", verify);
        run.start(verify);
        const auto outcome = passkey.verify_assertion(fields);
        if (const auto* rejected = std::get_if<checkin::JsonResponse>(&outcome)) run.fail(verify, {kind_of(*rejected), false, std::nullopt}, UnitEffect::none);
        const auto attestation = passkey.issue_attestation(std::get<checkin::VerifiedAssertion>(outcome));
        run.done(verify, UnitEffect::committed, verified_by("passkey", "medium"));
        run.start(record);
        auto attendance = record_attendance(run, record, passkey.send_attendance(attestation));
        // 出席の証明は使い終わっているので、画面へも記録へも出さない。
        return Json{{"ok", true}, {"attendance", std::move(attendance)}, {"method", "passkey"}, {"assurance", "medium"}};
    };
    chains.add(std::move(out));
}

void add_session_checkin_chain(chain::ScreenChains& chains, const SessionCheckinChainDeps& deps) {
    chain::ScreenChain out;
    out.declaration = declaration(kSessionCheckinOperation, "login-checkin", kSessionTimeoutMs, 4);
    out.check = [](const std::string&, const Json& fields) -> std::optional<ChainError> {
        if (server::string_field(fields, "accessToken").value_or("").empty()) return ChainError::invalid_argument;
        return std::nullopt;
    };
    out.work = [deps](ChainRun& run, const std::string&, const Json& fields) {
        const auto identify = run.add("identify");
        const auto profile = run.add_optional("profile", identify);
        const auto record = run.add("record", identify);
        run.start(identify);
        const auto identified = checkin::identify_by_token(deps.login, fields.at("accessToken").get<std::string>());
        if (const auto* refused = std::get_if<checkin::IdentityRefused>(&identified)) {
            run.fail(identify, {refused->is_unavailable ? "identity-unavailable" : "identity-refused", refused->is_unavailable, std::nullopt}, UnitEffect::none);
        }
        const auto& user_id = std::get<std::string>(identified);
        const auto attestation = checkin::issue_low_attestation(deps.login, user_id, "session");
        run.done(identify, UnitEffect::committed, verified_by("session", "low"));

        // プロフィールは表示のためだけなので、出席の記録と並べて読む。
        std::optional<checkin::VantanUserProfile> found;
        std::jthread reading([&] {
            const server::Turn::Hold hold(deps.turn);
            try {
                run.start(profile);
                found = checkin::find_profile(deps.login, user_id, "session check-in");
                if (!found) run.fail(profile, {"profile-unavailable", true, std::nullopt}, UnitEffect::none);
                run.done(profile, UnitEffect::none, profile_value(found));
            } catch (const chain::ChainStopped&) {
                return; // 任意の段なので、出席はそのまま進める
            }
        });
        const auto join = [&] {
            const server::Turn::Release release(deps.turn);
            if (reading.joinable()) reading.join();
        };
        Json attendance;
        try {
            run.start(record);
            attendance = record_attendance(run, record, deps.send_attendance(attestation));
        } catch (...) {
            join();
            throw;
        }
        join();
        return Json{{"profile", profile_value(found)}, {"attendance", std::move(attendance)}};
    };
    chains.add(std::move(out));
}

} // namespace ostiarius::routes
