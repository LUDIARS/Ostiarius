// Domain: cernere-integration
#include "cernere/credential_sync.hpp"

#include <algorithm>
#include <vector>

#include "server/message.hpp"
#include "server/url_encode.hpp"
#include "contracts/contract_runtime.hpp" /* augur-inject:import:a9fc8726 */
#include "../contracts/start_cernere_sync.hpp" /* augur-inject:contract-predicate:eda4fa2f */

namespace ostiarius::cernere {

namespace {

using lapilli::Json;

constexpr double kMinIntervalMs = 1000;
constexpr double kMaxIntervalMs = 2147483647;

std::vector<std::string> strings_of(const Json* items) {
    std::vector<std::string> out;
    if (!items || !items->is_array()) return out;
    for (const auto& item : *items) {
        if (item.is_string()) out.push_back(item.get<std::string>());
    }
    return out;
}

/** 必須の 3 値が揃わない行は飛ばす。 */
std::optional<store::CredentialInput> read_credential(const Json& item) {
    const auto user_id = server::string_field(item, "userId");
    const auto credential_id = server::string_field(item, "credentialId");
    const auto public_key = server::string_field(item, "publicKey");
    if (!user_id || user_id->empty() || !credential_id || credential_id->empty() || !public_key || public_key->empty()) return std::nullopt;
    store::CredentialInput out;
    out.userId = *user_id;
    out.credentialId = *credential_id;
    out.publicKey = *public_key;
    if (const auto* counter = server::field(item, "counter"); counter && counter->is_number()) {
        out.counter = static_cast<std::int64_t>(lapilli::json::js_number_value(*counter));
    }
    out.transports = strings_of(server::field(item, "transports"));
    out.roles = strings_of(server::field(item, "roles"));
    return out;
}

/** facilityIds が無い行は要求の facilityId での絞り込みを信じる。あれば自分の会場を含むこと。 */
bool belongs_to(const Json& item, const std::string& facility_id) {
    const auto* ids = server::field(item, "facilityIds");
    if (!ids || !ids->is_array()) return true;
    const auto facilities = strings_of(ids);
    return std::ranges::find(facilities, facility_id) != facilities.end();
}

struct Export {
    std::vector<store::CredentialInput> credentials;
    /** 応答が「この会場の全部」と言っている (C++ 版の Cernere)。Node 版は言わないので、控えから消す根拠にしない。 */
    bool is_complete = false;
    bool has_unreadable = false;
};

Export fetch_credentials(const CredentialSyncOptions& options) {
    portus::FetchRequest request;
    request.headers = {{"authorization", "Bearer " + options.service_token()}};
    const auto response = options.fetch(options.base_url + "/api/auth/passkey/export?facilityId=" + server::encode_uri_component(options.facility_id), request);
    if (!response.ok()) throw std::runtime_error("export failed: HTTP " + std::to_string(response.status));
    const auto body = lapilli::json::try_parse(response.body);
    if (!body) throw std::runtime_error("応答が JSON ではありません");
    Export out;
    if (const auto* facility = server::field(body, "facilityId")) {
        if (!facility->is_string() || facility->get<std::string>() != options.facility_id) throw std::runtime_error("別の会場の応答です");
        out.is_complete = true;
    }
    const auto* items = server::field(body, "credentials");
    if (!items || !items->is_array()) return out;
    for (const auto& item : *items) {
        auto parsed = read_credential(item);
        if (!parsed) out.has_unreadable = true;
        else if (belongs_to(item, options.facility_id)) out.credentials.push_back(std::move(*parsed));
    }
    return out;
}

/** 応答に無い行を消してよいか。所属の登録漏れや崩れた応答で、会場の全員が使えなくなるのを防ぐ。 */
bool may_remove(const Export& received, const CredentialSyncOptions& options) {
    if (!received.is_complete) return false;
    if (received.has_unreadable) {
        options.log("[ostiarius] passkey sync 警告: 読めない行があるので、応答に無い公開鍵を消していません");
        return false;
    }
    const auto cached = options.db.count_credentials();
    if (received.credentials.empty() && cached > 0) {
        options.log("[ostiarius] passkey sync 警告: この会場の所属者が 0 件と返りました。控えの " + std::to_string(cached) +
                    " 件は消していません。Cernere でこの会場の所属の登録を確かめてください");
        return false;
    }
    return true;
}

} // namespace

std::int64_t sync_credentials(const CredentialSyncOptions& options) {
    const auto total = [&] { return "(cache total=" + std::to_string(options.db.count_credentials()) + ")"; };
    try {
        const auto received = fetch_credentials(options);
        std::string removed;
        if (may_remove(received, options)) {
            removed = ", removed " + std::to_string(options.db.replace_credentials(received.credentials));
        } else {
            options.db.upsert_credentials(received.credentials);
        }
        const auto synced = static_cast<std::int64_t>(received.credentials.size());
        options.log("[ostiarius] passkey sync ok: upserted " + std::to_string(synced) + removed + " " + total());
        return synced;
    } catch (const std::exception& error) {
        options.log(std::string("[ostiarius] passkey sync 失敗: ") + error.what() + " — 前回キャッシュで継続 " + total());
        return -1;
    }
}

std::unique_ptr<server::PeriodicJob> start_cernere_sync(CernereSyncSchedule schedule) { return ::augur::invoke_observed(::augur::ContractSpec{"C-9", "9984d7bb", "src/cernere/credential_sync.cpp:77"}, ostiarius::contracts::start_cernere_sync_checks, [&]() -> std::unique_ptr<server::PeriodicJob> { /* augur-inject:contract-wrap:9984d7bb */
    const double interval = schedule.interval_ms >= kMinIntervalMs ? std::min(schedule.interval_ms, kMaxIntervalMs) : kMinIntervalMs;
    return std::make_unique<server::PeriodicJob>(std::chrono::milliseconds(static_cast<std::int64_t>(interval)), std::move(schedule.sync),
                                                 server::PeriodicJob::FirstRun::now);
}, schedule); /* augur-inject:contract-end:9984d7bb */ }

} // namespace ostiarius::cernere
