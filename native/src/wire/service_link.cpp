// Domain: service-link
#include "wire/service_link.hpp"

#include <atomic>
#include <stdexcept>
#include <thread>
#include <utility>

#include <celeritas/node.hpp>

#include "cernere/profile_client.hpp"
#include "portus/cbor.hpp"
#include "portus/service_session.hpp"
#include "portus/service_trust.hpp"
#include "portus/tls_mutual.hpp"
#include "server/fetch.hpp"

namespace ostiarius::wire {

namespace {

using Clock = std::chrono::steady_clock;
using portus::Json;

constexpr const char* kCernere = "cernere";
constexpr std::uint16_t kCommand = 0x0504;
constexpr std::uint16_t kUnauthenticated = 0x0502;
constexpr std::uint16_t kCommandFailed = 0x0508;
constexpr std::chrono::milliseconds kLookAgain{20};

std::string encoded(const Json& params) {
    auto bytes = portus::cbor_encode(params);
    if (!bytes.bytes) throw std::runtime_error("cannot encode a request");
    return *std::move(bytes.bytes);
}

/** 失敗の種類。ほかの番号 (資格や形の誤り) は、そのまま番号で示す。 */
std::string failure_code(const celeritas::Refused& refused) {
    if (refused.code == kCommandFailed && refused.diagnostics.is_array() && !refused.diagnostics.items().empty()) {
        const auto& first = refused.diagnostics.items().front();
        const auto* code = first.is_object() ? first.find("code") : nullptr;
        if (code != nullptr && code->is_string()) return code->as_string();
    }
    return "session_error_" + std::to_string(refused.code);
}

} // namespace

struct ServiceLink::Impl {
    const ServiceLinkOptions options;
    server::Turn& turn;
    std::string key_sha256;
    std::atomic<bool> is_stopped{false};
    portus::ServiceTrust trust;
    std::unique_ptr<celeritas::Node> node;
    std::unique_ptr<portus::ServiceSession> session;

    Impl(ServiceLinkOptions given, server::Turn& shared_turn)
        : options(std::move(given)), turn(shared_turn), trust(options.link.service, {.service = kCernere, .keys = {options.link.cernere_key_sha256}}) {
        celeritas::NodeOptions node_options;
        node_options.service = options.link.service;
        node_options.identity.private_key_pem = options.link.private_key_pem;
        node_options.identity.certificate_pem = portus::tls_self_signed(options.link.private_key_pem);
        key_sha256 = portus::tls_key_sha256(node_options.identity.certificate_pem).value();
        node_options.peer_check = [this](const celeritas::PeerKey& key) { return trust.service_for_key(key.sha256); };
        node_options.local = false; // 会場は頼むだけで、受けない
        node_options.log = [log = options.log](const std::string& line) { log("[ostiarius] service link: " + line); };
        auto started = celeritas::Node::start(std::move(node_options));
        if (!started.node) throw std::runtime_error("service link: " + std::string(celeritas::to_string(started.error)));
        node = std::move(started.node);
        static_cast<void>(node->peer({.service = kCernere, .local_name = options.cernere_local_name, .url = options.link.cernere_url}));

        portus::ServiceSessionOptions session_options;
        session_options.client_id = options.client_id;
        session_options.client_secret = options.client_secret;
        session_options.key_sha256 = key_sha256;
        session_options.call = [this](portus::ServiceLinkOperation operation, const std::string& auth, const Json& params,
                                      std::chrono::milliseconds wait) -> portus::ServiceLinkAnswer {
            auto answer = ask(static_cast<std::uint16_t>(operation), auth, params, wait);
            return {std::move(answer.body), answer.refused ? answer.refused->message : answer.reason};
        };
        session_options.changed = [this] { node->recheck_peers(); };
        session_options.log = [log = options.log](const std::string& line) { log("[ostiarius] service link: " + line); };
        session = std::make_unique<portus::ServiceSession>(trust, std::move(session_options));
        session->start();
    }

    celeritas::Answer ask(std::uint16_t operation, const std::string& auth, const Json& params, std::chrono::milliseconds wait) const {
        return node->peer({.service = kCernere})
            .call({.operation = operation, .contract_version = portus::kServiceLinkVersion, .service_auth = auth, .params = encoded(params)}, wait);
    }

    /** Cernere を呼ぶ資格。開いていなければ、開くまで待つ。 */
    std::string token(Clock::time_point due) {
        while (!is_stopped) {
            if (auto token = session->token_for(kCernere)) return *std::move(token);
            if (Clock::now() >= due) break;
            std::this_thread::sleep_for(kLookAgain);
        }
        throw std::runtime_error("Cernere との接続が開いていません");
    }

    celeritas::Answer command(const Json& params, Clock::time_point due) {
        // 資格を断られた要求は、相手で動いていない。登録の変化の直後だけ起きるので、取り直して 1 度だけ頼み直す。
        for (bool is_retry = false;; is_retry = true) {
            const auto auth = token(due);
            const auto left = std::max(std::chrono::duration_cast<std::chrono::milliseconds>(due - Clock::now()), std::chrono::milliseconds(1));
            auto answer = ask(kCommand, auth, params, left);
            if (is_retry || !answer.refused || answer.refused->code != kUnauthenticated) return answer;
            session->forget_token(kCernere);
        }
    }
};

ServiceLink::ServiceLink(ServiceLinkOptions options, server::Turn& turn) : impl_(std::make_unique<Impl>(std::move(options), turn)) {}
ServiceLink::~ServiceLink() { stop(); }
const std::string& ServiceLink::key_sha256() const { return impl_->key_sha256; }

void ServiceLink::stop() {
    if (impl_->is_stopped.exchange(true)) return;
    impl_->node->stop();
    impl_->session->stop();
}

CommandAnswer ServiceLink::command(const std::string& module, const std::string& action, const lapilli::Json& payload, std::chrono::milliseconds timeout) {
    const auto params = Json::object({{"module", module}, {"action", action}, {"payload", lapilli::json::stringify(payload)}});
    celeritas::Answer answer;
    {
        const server::Turn::Release release(impl_->turn);
        answer = impl_->command(params, Clock::now() + timeout);
    }
    if (answer.refused) return {std::nullopt, failure_code(*answer.refused), answer.refused->message};
    if (!answer.body) throw std::runtime_error("Cernere から答えがありません: " + answer.reason);
    const auto* text = answer.body->find("result");
    auto result = text != nullptr && text->is_string() ? lapilli::json::try_parse(text->as_string()) : std::nullopt;
    if (!result) throw std::runtime_error("応答が JSON ではありません");
    return {std::move(result), {}, {}};
}

cernere::IdentityCall identity_over_link(ServiceLink& link, std::string facility_id) {
    return [&link, facility_id = std::move(facility_id)](cernere::IdentityCommand command, const lapilli::Json& payload,
                                                         std::optional<std::chrono::milliseconds> timeout) -> cernere::IdentityAnswer {
        const auto action = [&] {
            switch (command) {
            case cernere::IdentityCommand::roster: return "roster";
            case cernere::IdentityCommand::passkey_export: return "passkey-export";
            case cernere::IdentityCommand::face_consents: return "face-consents";
            case cernere::IdentityCommand::face_revocations: return "face-revocations";
            case cernere::IdentityCommand::revoke_face_consent: break;
            }
            return "face-consent/revoke";
        }();
        auto asked = payload;
        if (!asked.contains("facilityId")) asked["facilityId"] = facility_id;
        auto answer = link.command("identity", action, asked, timeout.value_or(std::chrono::milliseconds(server::kSyncTimeoutMs)));
        if (answer.result) return {std::move(answer.result), {}, false};
        return {std::nullopt, answer.code + " " + answer.message, answer.code == "not_found" && answer.message.starts_with("Unknown command")};
    };
}

std::optional<checkin::VantanUserProfile> profile_over_link(ServiceLink& link, const std::string& user_id) {
    const auto answer = link.command(cernere::kProfileModule, cernere::kProfileAction, cernere::profile_request(user_id),
                                     std::chrono::milliseconds(server::kScreenTimeoutMs));
    if (!answer.result) throw std::runtime_error(answer.message);
    return cernere::profile_from(*answer.result);
}

} // namespace ostiarius::wire
