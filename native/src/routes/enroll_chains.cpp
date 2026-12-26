// Domain: face-verification
#include "routes/enroll_chains.hpp"

#include <utility>

#include "face/verification_flow.hpp"

namespace ostiarius::routes {

using chain::ChainRun;
using lapilli::Json;
using portus::ChainError;
using portus::UnitEffect;

namespace {

/** 同意文・service token・コードの交換の 8 秒ずつに、自分の処理の 2 秒を足した。 */
constexpr std::int64_t kStartTimeoutMs = 26'000;
/** 同意の記録の 8 秒に 2 秒を足した。 */
constexpr std::int64_t kConsentTimeoutMs = 10'000;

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

bool has_text(const Json& fields, std::string_view name) {
    const auto* value = server::field(fields, name);
    return value && value->is_string() && !value->get<std::string>().empty();
}

struct Started {
    std::string enroll_id;
    std::string student_user_id;
    cernere::ConsentPolicy policy;
};

/** wanted があれば、その人の認証コードだけを通す。 */
Started start_enrollment(const EnrollRouteDeps& deps, ChainRun& run, const std::string& staff, const std::string& code, const std::optional<std::string>& wanted) {
    const auto fetch_policy = run.add("fetch-policy");
    const auto resolve = run.add("resolve-student", fetch_policy);
    const auto open = run.add("open", resolve);

    // 認証コードは 1 回しか使えないので、先に同意文を取る。
    run.start(fetch_policy);
    auto policy = consent_policy(deps.consent, deps.uses_cernere_consent);
    if (!policy) run.fail(fetch_policy, {"policy-unavailable", true, std::nullopt}, UnitEffect::none);
    run.done(fetch_policy, UnitEffect::none);

    run.start(resolve);
    auto student = deps.student_auth.resolve(code);
    if (!student) run.fail(resolve, {"student-auth-failed", false, std::nullopt}, UnitEffect::unknown);
    if (wanted && student->user_id != *wanted) run.fail(resolve, {"student-mismatch", false, std::nullopt}, UnitEffect::committed);
    run.done(resolve, UnitEffect::committed);

    run.start(open);
    auto id = deps.enrollment.start(student->user_id, staff, std::move(student->access_token), policy->version);
    run.done(open, UnitEffect::committed);
    return {std::move(id), std::move(student->user_id), std::move(*policy)};
}

chain::ScreenChain enroll_start(const EnrollRouteDeps& deps) {
    chain::ScreenChain out;
    out.declaration = declaration(kEnrollStartOperation, "enroll-start", kStartTimeoutMs, 4);
    out.check = [](const std::string&, const Json& fields) -> std::optional<ChainError> {
        if (!has_text(fields, "studentAuthCode")) return ChainError::invalid_argument;
        return std::nullopt;
    };
    out.work = [deps](ChainRun& run, const std::string& staff, const Json& fields) {
        const auto started = start_enrollment(deps, run, staff, fields.at("studentAuthCode").get<std::string>(), std::nullopt);
        return Json{{"enrollId", started.enroll_id},
                    {"student", Json{{"userId", started.student_user_id}, {"hint", face::subject_hint(started.student_user_id)}}},
                    {"consent", enroll_prompt_consent(started.policy)},
                    {"shots", enroll_prompt_shots()}};
    };
    return out;
}

chain::ScreenChain reenroll_start(const EnrollRouteDeps& deps) {
    chain::ScreenChain out;
    out.declaration = declaration(kReenrollStartOperation, "reenroll-start", kStartTimeoutMs, 4);
    out.check = [](const std::string&, const Json& fields) -> std::optional<ChainError> {
        if (!has_text(fields, "userId") || !has_text(fields, "studentAuthCode")) return ChainError::invalid_argument;
        return std::nullopt;
    };
    out.work = [deps](ChainRun& run, const std::string& staff, const Json& fields) {
        const auto started =
            start_enrollment(deps, run, staff, fields.at("studentAuthCode").get<std::string>(), fields.at("userId").get<std::string>());
        return Json{{"enrollId", started.enroll_id}, {"consent", enroll_prompt_consent(started.policy)}, {"shots", enroll_prompt_shots()}};
    };
    return out;
}

[[noreturn]] void fail_record(const EnrollRouteDeps& deps, ChainRun& run, const std::string& step, const std::string& enroll_id,
                              std::optional<cernere::ConsentFailure> failure) {
    switch (failure.value_or(cernere::ConsentFailure::unknown)) {
    case cernere::ConsentFailure::policy_outdated:
        // 示した文面が古くなったので、この登録では同意を取り直せない。始めからやり直してもらう。
        deps.enrollment.cancel(enroll_id);
        run.fail(step, {"policy-changed", false, std::nullopt}, UnitEffect::none);
        break;
    case cernere::ConsentFailure::refused:
        run.fail(step, {"consent-refused", false, std::nullopt}, UnitEffect::none);
        break;
    case cernere::ConsentFailure::unknown: break;
    }
    run.fail(step, {"cernere-unavailable", false, std::nullopt}, UnitEffect::unknown);
}

chain::ScreenChain enroll_consent(const EnrollRouteDeps& deps) {
    chain::ScreenChain out;
    out.declaration = declaration(kEnrollConsentOperation, "enroll-consent", kConsentTimeoutMs, 3);
    out.check = [&enrollment = deps.enrollment](const std::string& staff, const Json& fields) -> std::optional<ChainError> {
        const auto* accepted = server::field(fields, "accepted");
        if (!has_text(fields, "enrollId") || !accepted || *accepted != Json(true)) return ChainError::invalid_argument;
        const auto* session = enrollment.get(fields.at("enrollId").get<std::string>());
        if (session && session->staff_user_id != staff) return ChainError::forbidden;
        return std::nullopt; // 無いか切れた登録は、段の失敗で答える (出し直しにも同じ答えを返せるように)
    };
    out.work = [deps](ChainRun& run, const std::string&, const Json& fields) {
        const auto id = fields.at("enrollId").get<std::string>();
        const auto record = run.add("record");
        const auto copy = run.add("copy", record);
        run.start(record);
        const auto* found = deps.enrollment.get(id);
        if (!found) run.fail(record, {"enrollment-expired", false, std::nullopt}, UnitEffect::none);
        // Cernere を待つ間に登録が消えることがあるので、要る値は先に写す。
        const face::Enrollment session = *found;
        const auto [recorded, failure] = record_consent(deps, id, session.student_access_token, session.consent_policy_version);
        if (!recorded) fail_record(deps, run, record, id, failure);
        // Cernere が受けた同意の写しは、チェーンの期限が過ぎていても残す。
        const bool is_kept = keep_consent(deps, id, session.student_user_id, *recorded);
        run.done(record, UnitEffect::committed, Json{{"policyVersion", recorded->policy_version}});
        run.start(copy);
        if (!is_kept) run.fail(copy, {"enrollment-expired", false, std::nullopt}, UnitEffect::none);
        run.done(copy, UnitEffect::committed);
        return Json{{"ok", true}, {"policyVersion", recorded->policy_version}};
    };
    return out;
}

} // namespace

void add_enroll_chains(chain::ScreenChains& chains, const EnrollRouteDeps& deps) {
    chains.add(enroll_start(deps));
    chains.add(enroll_consent(deps));
    chains.add(reenroll_start(deps));
}

} // namespace ostiarius::routes
