// Domain: tls-acme-dns01
#include "acme/cli.hpp"

#include <array>
#include <cmath>
#include <map>
#include <stdexcept>
#include <utility>

#include "acme/excubitor_token.hpp"
#include "acme/keys.hpp"
#include "lapilli/fs.hpp"
#include "lapilli/js_math.hpp"
#include "lapilli/text.hpp"

namespace ostiarius::acme {

namespace {

constexpr const char* kProductionDirectory = "https://acme-v02.api.letsencrypt.org/directory";
constexpr const char* kStagingDirectory = "https://acme-staging-v02.api.letsencrypt.org/directory";
constexpr const char* kUsage = "usage: ostiarius-native tls issue | renew [--hostname <fqdn> ...]";
constexpr const char* kIssued =
    "Certificate issued. Register these Excubitor Vault environment names: OSTIARIUS_TLS_CERTIFICATE_PEM, OSTIARIUS_TLS_PRIVATE_KEY_PEM, "
    "OSTIARIUS_TLS_MODE=required";
constexpr double kDayMs = 86'400'000;
constexpr std::size_t kMaxCertificateBytes = 256 * 1024;

constexpr std::array<std::pair<std::string_view, std::string_view>, 7> kOptions = {{
    {"--account-key-path", "OSTIARIUS_ACME_ACCOUNT_KEY_PATH"},
    {"--directory", "OSTIARIUS_ACME_DIRECTORY"},
    {"--email", "OSTIARIUS_ACME_EMAIL"},
    {"--hostname", "OSTIARIUS_LAN_HOSTNAME"},
    {"--output-dir", "OSTIARIUS_ACME_OUTPUT_DIR"},
    {"--renew-before-days", "OSTIARIUS_ACME_RENEW_BEFORE_DAYS"},
    {"--token", "CLOUDFLARE_DNS_API_TOKEN"},
}};

/** `--name value` の並びを、同じ意味の環境変数の値として重ねる。 */
config::Env with_overrides(const std::vector<std::string>& args, const config::Env& env) {
    std::map<std::string, std::string, std::less<>> overrides;
    for (std::size_t i = 1; i < args.size(); i += 2) {
        std::string_view variable;
        for (const auto& [option, name] : kOptions) {
            if (option == args[i]) variable = name;
        }
        if (variable.empty() || i + 1 >= args.size() || args[i + 1].starts_with("--")) throw std::runtime_error("Invalid CLI option: " + args[i]);
        overrides[std::string(variable)] = args[i + 1];
    }
    return [overrides = std::move(overrides), env](std::string_view name) {
        const auto found = overrides.find(name);
        return found == overrides.end() ? env(name) : std::optional<std::string>(found->second);
    };
}

/** 空白だけの値は未設定と同じに扱う。 */
std::string value_of(const config::Env& env, std::string_view name, std::string_view fallback = {}) {
    std::string value = lapilli::text::js_trim(env(name).value_or(""));
    return value.empty() ? std::string(fallback) : value;
}

struct Settings {
    bool only_if_due = false;
    double renew_before_days = 0;
    IssueOptions issue;
};

/** 秘密でない設定を先に確かめる。token はここでは要らない。 */
Settings read_settings(const std::vector<std::string>& args, const config::Env& env) {
    if (args.empty() || (args[0] != "issue" && args[0] != "renew")) throw std::runtime_error(kUsage);
    std::string missing;
    for (const char* name : {"OSTIARIUS_LAN_HOSTNAME", "OSTIARIUS_ACME_EMAIL"}) {
        if (value_of(env, name).empty()) missing += (missing.empty() ? "" : ", ") + std::string(name);
    }
    if (!missing.empty()) throw std::runtime_error("Missing required environment variables: " + missing);
    Settings out;
    out.only_if_due = args[0] == "renew";
    out.renew_before_days = lapilli::js_math::js_to_number(value_of(env, "OSTIARIUS_ACME_RENEW_BEFORE_DAYS", "30"));
    if (!std::isfinite(out.renew_before_days) || out.renew_before_days < 0) {
        throw std::runtime_error("OSTIARIUS_ACME_RENEW_BEFORE_DAYS must be a non-negative number");
    }
    const std::string directory = value_of(env, "OSTIARIUS_ACME_DIRECTORY", "production");
    out.issue.account_key_path = lapilli::fs::from_utf8(value_of(env, "OSTIARIUS_ACME_ACCOUNT_KEY_PATH", "data/acme/account.key"));
    out.issue.directory_url = directory == "production" ? kProductionDirectory : directory == "staging" ? kStagingDirectory : directory;
    out.issue.email = value_of(env, "OSTIARIUS_ACME_EMAIL");
    out.issue.hostname = value_of(env, "OSTIARIUS_LAN_HOSTNAME");
    out.issue.output_dir = lapilli::fs::from_utf8(value_of(env, "OSTIARIUS_ACME_OUTPUT_DIR", "data/acme"));
    return out;
}

} // namespace

bool should_renew(std::string_view certificate_pem, double renew_before_days, std::int64_t now) {
    const auto expires_at = certificate_expiry(certificate_pem);
    return !expires_at || static_cast<double>(*expires_at) <= static_cast<double>(now) + renew_before_days * kDayMs;
}

std::string run_cli(const std::vector<std::string>& args, const config::Env& env, const Io& io) {
    const auto values = with_overrides(args, env);
    auto settings = read_settings(args, values);
    settings.issue.cloudflare_token = resolve_cloudflare_token(values, io.fetch);
    if (settings.only_if_due) {
        const auto path = settings.issue.output_dir / "fullchain.pem";
        const std::string certificate = std::filesystem::exists(path) ? lapilli::fs::read_file_or_throw(path, kMaxCertificateBytes) : std::string();
        if (!should_renew(certificate, settings.renew_before_days, io.now())) return "already valid";
    }
    issue_certificate(settings.issue, io);
    return kIssued;
}

} // namespace ostiarius::acme
