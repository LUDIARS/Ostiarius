// Domain: service-link
// Cernere との、サービスどうしの接続。相手は、同じ決まりで答える偽の Cernere (鍵はその場で作る使い捨て)。
#include <atomic>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <openssl/evp.h>
#include <openssl/pem.h>

#include <celeritas/node.hpp>

#include "cernere/consent_client.hpp"
#include "cernere/credential_sync.hpp"
#include "cernere/face_sync.hpp"
#include "config/config.hpp"
#include "face/review.hpp"
#include "lapilli/test/check.hpp"
#include "portus/cbor.hpp"
#include "portus/crypto.hpp"
#include "portus/service_frame.hpp"
#include "portus/tls_mutual.hpp"
#include "temp_dir.hpp"
#include "wire/service_link.hpp"

namespace {

using namespace std::chrono_literals;
using lapilli::Json;
using Fields = portus::Json;
namespace cernere = ostiarius::cernere;
namespace config = ostiarius::config;
namespace server = ostiarius::server;
namespace store = ostiarius::store;
namespace wire = ostiarius::wire;

struct KeyPair {
    std::string private_pem;
    std::string fingerprint;
    KeyPair() {
        const std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)> key(EVP_PKEY_Q_keygen(nullptr, nullptr, "ED25519"), &EVP_PKEY_free);
        const std::unique_ptr<BIO, decltype(&BIO_free_all)> bio(BIO_new(BIO_s_mem()), &BIO_free_all);
        PEM_write_bio_PrivateKey(bio.get(), key.get(), nullptr, nullptr, 0, nullptr, nullptr);
        private_pem.resize(static_cast<std::size_t>(BIO_pending(bio.get())));
        BIO_read(bio.get(), private_pem.data(), static_cast<int>(private_pem.size()));
        fingerprint = portus::tls_key_sha256(portus::tls_self_signed(private_pem)).value();
    }
};

std::string encoded(const Fields& value) { return portus::cbor_encode(value).bytes.value(); }

/** service-link.md のとおりに答える。操作の答えは、試験が action ごとに決める。 */
class FakeCernere {
public:
    struct Reply {
        std::string code;
        std::string text;  // 成功なら答えの JSON、失敗なら文言
    };

    explicit FakeCernere(const KeyPair& venue) : local_name("cernere-test-" + key.fingerprint.substr(0, 16)) {
        celeritas::NodeOptions options;
        options.service = "cernere";
        options.local_name = local_name;
        options.identity = {.certificate_pem = portus::tls_self_signed(key.private_pem), .private_key_pem = key.private_pem};
        options.peer_check = [expected = venue.fingerprint](const celeritas::PeerKey& peer) {
            return peer.sha256 == expected ? std::optional<std::string>("ostiarius") : std::nullopt;
        };
        options.verify = [this](const celeritas::Credentials& c) -> std::optional<celeritas::Caller> {
            const bool ok = c.operation == 0x0501 ? c.service_auth == "client:secret" : c.service_auth == "token-" + std::to_string(generation);
            return ok ? std::optional(celeritas::Caller{.service = c.connected_service}) : std::nullopt;
        };
        const auto add = [&](std::uint16_t number, std::function<void(const celeritas::Request&, const celeritas::Reply&)> handle) {
            celeritas::Operation operation;
            operation.number = number;
            operation.contract_versions = {1};
            operation.errors = {.version_unsupported = 0x0501, .unauthenticated = 0x0502, .busy = 0x0506, .unavailable = 0x0507};
            operation.handle = [handle = std::move(handle)](celeritas::Request&& request, const celeritas::Reply& reply) { handle(request, reply); };
            options.operations.push_back(std::move(operation));
        };
        add(0x0501, [this](const celeritas::Request&, const celeritas::Reply& reply) {
            auto keys = Fields::array();
            keys.push_back(Fields::object({{"kid", "v1"}, {"publicKey", portus::base64_encode(std::string(32, 'k'))}}));
            auto answer = token();
            answer.set("session", "s");
            answer.set("register", Fields::object({{"revision", "r"}, {"signingKeys", std::move(keys)}, {"peers", Fields::array()}}));
            reply.finish(encoded(answer));
        });
        add(0x0502, [this](const celeritas::Request&, const celeritas::Reply& reply) { reply.finish(encoded(token())); });
        add(0x0503, [this](const celeritas::Request&, const celeritas::Reply& reply) {
            const std::lock_guard lock(mutex);
            waiting.push_back(reply); // 変化が無いので、答えずに持っておく
        });
        add(0x0504, [this](const celeritas::Request& request, const celeritas::Reply& reply) {
            const auto name = request.params.at("module").as_string() + " " + request.params.at("action").as_string();
            Reply answer{"not_found", "Unknown command: " + name};
            {
                const std::lock_guard lock(mutex);
                received.push_back(name + " " + request.params.at("payload").as_string());
                if (const auto found = replies.find(name); found != replies.end()) answer = found->second;
            }
            if (answer.code == "silent") {
                const std::lock_guard lock(mutex);
                waiting.push_back(reply);
            } else if (answer.code.empty()) {
                reply.finish(encoded(Fields::object({{"result", answer.text}})));
            } else {
                auto diagnostics = Fields::array();
                diagnostics.push_back(Fields::object({{"code", answer.code}}));
                reply.refuse({.code = 0x0508, .message = answer.text, .diagnostics = encoded(diagnostics)});
            }
        });
        node = celeritas::Node::start(std::move(options)).node;
        LAPILLI_CHECK(node != nullptr);
    }
    ~FakeCernere() { node->stop(); }

    void answer(const std::string& name, const Json& body) {
        const std::lock_guard lock(mutex);
        replies[name] = {"", lapilli::json::stringify(body)};
    }
    void refuse(const std::string& name, const std::string& code, const std::string& text) {
        const std::lock_guard lock(mutex);
        replies[name] = {code, text};
    }
    /** client secret の入れ替え。前の資格を断り、待っている要求にセッションの終わりを返す。 */
    void rotate() {
        ++generation;
        const std::lock_guard lock(mutex);
        for (const auto& reply : std::exchange(waiting, {})) reply.refuse({.code = 0x0505, .message = "the session is closed"});
    }
    std::vector<std::string> taken() {
        const std::lock_guard lock(mutex);
        return std::exchange(received, {});
    }

    KeyPair key;
    std::string local_name;
    std::atomic<int> generation{1};

private:
    Fields token() const { return Fields::object({{"token", "token-" + std::to_string(generation)}, {"expiresInMs", 900000}}); }

    std::mutex mutex;
    std::map<std::string, Reply> replies;
    std::vector<std::string> received;
    std::vector<celeritas::Reply> waiting;
    std::unique_ptr<celeritas::Node> node;
};

struct Venue {
    explicit Venue(const FakeCernere& cernere, const KeyPair& own, const std::string& expected_key)
        : link({.link = {.service = "ostiarius", .private_key_pem = own.private_pem, .cernere_key_sha256 = expected_key, .cernere_url = {}},
                .client_id = "client",
                .client_secret = "secret",
                .log = [](const std::string&) {},
                .cernere_local_name = cernere.local_name},
               turn) {}
    server::Turn turn;
    wire::ServiceLink link;
};

std::string failure_of(const std::function<void()>& run) {
    try {
        run();
    } catch (const std::exception& error) {
        return error.what();
    }
    return "ok";
}

} // namespace

LAPILLI_TEST("the link is used only when a key is set, and a wrong setting stops the start") {
    const auto resolve = [](std::map<std::string, std::string, std::less<>> values, bool has_credentials = true) {
        return config::resolve_service_link_config(config::env_from_map(std::move(values)), has_credentials);
    };
    const std::string digest(64, 'a');
    LAPILLI_CHECK(!resolve({}));
    LAPILLI_CHECK(!resolve({{"CERNERE_SERVICE_LINK_SHA256", digest}}));
    const auto set = resolve({{"OSTIARIUS_SERVICE_LINK_KEY", "one\\ntwo"}, {"CERNERE_SERVICE_LINK_SHA256", digest}, {"CERNERE_SERVICE_LINK_URL", "wss://cernere.test:8443"}});
    LAPILLI_CHECK(set && set->private_key_pem == "one\ntwo" && set->service == "ostiarius" && set->cernere_url == "wss://cernere.test:8443");
    LAPILLI_CHECK_EQ(resolve({{"OSTIARIUS_SERVICE_LINK_KEY", "key"}, {"CERNERE_SERVICE_LINK_SHA256", digest}, {"OSTIARIUS_SERVICE_LINK_NAME", "venue-a"}})->service, "venue-a");
    LAPILLI_CHECK_THROWS_AS(resolve({{"OSTIARIUS_SERVICE_LINK_KEY", "key"}}), config::ConfigError);
    LAPILLI_CHECK_THROWS_AS(resolve({{"OSTIARIUS_SERVICE_LINK_KEY", "key"}, {"CERNERE_SERVICE_LINK_SHA256", "ABC"}}), config::ConfigError);
    LAPILLI_CHECK_THROWS_AS(resolve({{"OSTIARIUS_SERVICE_LINK_KEY", "key"}, {"CERNERE_SERVICE_LINK_SHA256", digest}, {"CERNERE_SERVICE_LINK_URL", "https://cernere.test"}}),
                            config::ConfigError);
    LAPILLI_CHECK_THROWS_AS(resolve({{"OSTIARIUS_SERVICE_LINK_KEY", "key"}, {"CERNERE_SERVICE_LINK_SHA256", digest}}, false), config::ConfigError);
}

LAPILLI_TEST("the sync over the link stores the same rows as over HTTP") {
    const KeyPair own;
    FakeCernere fake(own);
    const Json credentials{{"credentials", Json::array({Json{{"userId", "u"}, {"credentialId", "c"}, {"publicKey", "k"}, {"counter", 3}}})}};
    const Json consents{{"consents", Json::array({Json{{"userId", "u"}, {"consentId", "one"}, {"policyVersion", "v1"}, {"at", "2026-12-01T00:00:00.000Z"}, {"revokedAt", nullptr}}})}};
    const Json revocations{{"revocations", Json::array()}};
    const Json roster{{"users", Json::array({Json{{"userId", "u"}, {"hint", "A.M."}, {"roles", Json::array({"member"})}},
                                             Json{{"userId", "s"}, {"hint", "S."}, {"roles", Json::array({"staff"})}}})}};
    fake.answer("identity passkey-export", credentials);
    fake.answer("identity face-consents", consents);
    fake.answer("identity face-revocations", revocations);
    fake.answer("identity roster", roster);
    fake.answer("identity face-consent/revoke", Json{{"ok", true}, {"revoked", 1}});
    Venue venue(fake, own, fake.key.fingerprint);

    const server::Fetch over_http = [&](const std::string& url, const portus::FetchRequest&) {
        portus::FetchResponse response;
        response.status = 200;
        const auto has = [&](const char* path) { return url.find(path) != std::string::npos; };
        response.body = lapilli::json::stringify(has("passkey") ? credentials : has("consents") ? consents : has("roster") ? roster : revocations);
        return response;
    };
    const auto rows = [&](const cernere::IdentityCall& call) {
        const ostiarius::test::TempDir dir;
        auto db = store::Store::open(dir.path / "ostiarius.db");
        const auto silent = [](const std::string&) {};
        const auto synced = cernere::sync_credentials({db, call, "place", silent});
        const auto faces = cernere::sync_face_data({db, call, "place", silent});
        const auto review = ostiarius::face::list_review_candidates(db, {call, "place", {"staff"}});
        std::string out = std::to_string(synced) + " " + std::to_string(db.count_credentials()) + " " + lapilli::json::stringify(faces.to_json());
        for (const auto& candidate : review.candidates) out += " " + candidate.user_id + ":" + candidate.hint;
        return out + (review.is_roster_available ? " roster" : "");
    };
    const server::Turn::Hold hold(venue.turn);
    const auto expected = rows(cernere::identity_over_http("http://cernere.test", cernere::static_service_token_provider("t"), over_http));
    LAPILLI_CHECK(expected.starts_with("1 1 ") && expected.ends_with(" u:A.M. roster"));
    LAPILLI_CHECK_EQ(rows(wire::identity_over_link(venue.link, "place")), expected);

    const auto asked = fake.taken();
    LAPILLI_CHECK_EQ(asked.size(), std::size_t{4});
    LAPILLI_CHECK_EQ(asked.at(0), R"(identity passkey-export {"facilityId":"place"})");
    LAPILLI_CHECK(asked.at(1).starts_with(R"(identity face-revocations {"facilityId":"place","since":")"));

    const cernere::ConsentClient consent("http://cernere.test", wire::identity_over_link(venue.link, "place"), "place", over_http);
    LAPILLI_CHECK(consent.revoke_consent({"u", "s"}));
    LAPILLI_CHECK_EQ(fake.taken().at(0), R"(identity face-consent/revoke {"userId":"u","facilityId":"place","revokedBy":"s"})");
    fake.refuse("identity face-consent/revoke", "forbidden", "Forbidden");
    LAPILLI_CHECK(!consent.revoke_consent({"u", "s"}));
}

LAPILLI_TEST("over the link too, only this venue's passkeys stay") {
    const KeyPair own;
    FakeCernere fake(own);
    Venue venue(fake, own, fake.key.fingerprint);
    const server::Turn::Hold hold(venue.turn);
    const ostiarius::test::TempDir dir;
    auto db = store::Store::open(dir.path / "ostiarius.db");
    const auto sync = [&](Json answer) {
        fake.answer("identity passkey-export", answer);
        cernere::sync_credentials({db, wire::identity_over_link(venue.link, "place"), "place", [](const std::string&) {}});
        std::string ids;
        for (const char* id : {"left", "stays", "other"}) ids += db.get_credential(id) ? std::string(id) + " " : "";
        return ids;
    };
    const auto row = [](const char* id, const char* facility) {
        return Json{{"userId", id}, {"credentialId", id}, {"publicKey", "k"}, {"facilityIds", Json::array({facility})}};
    };
    LAPILLI_CHECK_EQ(sync({{"facilityId", "place"}, {"credentials", Json::array({row("left", "place"), row("stays", "place"), row("other", "elsewhere")})}}), "left stays ");
    LAPILLI_CHECK_EQ(sync({{"facilityId", "place"}, {"credentials", Json::array({row("stays", "place")})}}), "stays ");
    LAPILLI_CHECK_EQ(sync({{"facilityId", "place"}, {"credentials", Json::array()}}), "stays ");
}

LAPILLI_TEST("the profile is read with the same request as over the WebSocket") {
    const KeyPair own;
    FakeCernere fake(own);
    Venue venue(fake, own, fake.key.fingerprint);
    const server::Turn::Hold hold(venue.turn);
    fake.answer("managed_project get_user_data", Json{{"name", "Aki"}, {"grade", "2"}, {"department_name", "Game"}, {"desired_job", nullptr}});
    const auto profile = wire::profile_over_link(venue.link, "u");
    LAPILLI_CHECK(profile && profile->name == "Aki" && profile->grade == 2);
    LAPILLI_CHECK_EQ(fake.taken().at(0),
                     R"(managed_project get_user_data {"userId":"u","targetProjectKey":"vantan_user","columns":["department_name","grade","name","desired_job"]})");
    fake.refuse("managed_project get_user_data", "forbidden", "not shared");
    LAPILLI_CHECK_EQ(failure_of([&] { wire::profile_over_link(venue.link, "u"); }), "not shared");
}

LAPILLI_TEST("refusals keep their kind, and the session is opened again after the credentials change") {
    const KeyPair own;
    FakeCernere fake(own);
    Venue venue(fake, own, fake.key.fingerprint);
    const server::Turn::Hold hold(venue.turn);
    fake.answer("identity roster", Json{{"users", Json::array()}});
    const auto ask = [&](const std::string& action) { return venue.link.command("identity", action, Json::object(), 3s); };
    LAPILLI_CHECK(ask("roster").result.has_value());
    const auto unknown = ask("nothing");
    LAPILLI_CHECK(!unknown.result && unknown.code == "not_found");
    const auto call = wire::identity_over_link(venue.link, "place");
    LAPILLI_CHECK(call(cernere::IdentityCommand::face_consents, Json::object(), 3s).is_unknown);
    fake.rotate(); // セッションを開き直して続ける
    LAPILLI_CHECK(failure_of([&] {
        const auto until = std::chrono::steady_clock::now() + 5s;
        while (!ask("roster").result && std::chrono::steady_clock::now() < until) std::this_thread::sleep_for(20ms);
    }) == "ok");
}

LAPILLI_TEST("an answer larger than one frame arrives whole") {
    const KeyPair own;
    FakeCernere fake(own);
    Venue venue(fake, own, fake.key.fingerprint);
    const server::Turn::Hold hold(venue.turn);
    Json users = Json::array();
    for (int i = 0; i < 10'000; ++i) users.push_back(Json{{"userId", "user-" + std::to_string(i)}, {"hint", "A.M."}, {"roles", Json::array({"member"})}});
    const Json roster{{"users", std::move(users)}};
    LAPILLI_CHECK(lapilli::json::stringify(roster).size() > std::size_t{10} * portus::kServiceFrameMaxWireBytes);
    fake.answer("identity roster", roster);
    const auto answer = venue.link.command("identity", "roster", Json::object(), 10s);
    LAPILLI_CHECK(answer.result == roster);
}

LAPILLI_TEST("no answer, a stranger's key and a stop all end the wait") {
    const KeyPair own;
    FakeCernere fake(own);
    {
        const KeyPair other;
        Venue venue(fake, own, other.fingerprint); // Cernere の鍵が、設定した指紋と違う
        const server::Turn::Hold hold(venue.turn);
        LAPILLI_CHECK_EQ(failure_of([&] { venue.link.command("identity", "roster", Json::object(), 300ms); }), "Cernere との接続が開いていません");
        LAPILLI_CHECK(fake.taken().empty());
    }
    Venue venue(fake, own, fake.key.fingerprint);
    fake.refuse("identity roster", "silent", "");
    {
        const server::Turn::Hold hold(venue.turn);
        LAPILLI_CHECK(failure_of([&] { venue.link.command("identity", "roster", Json::object(), 300ms); }).starts_with("Cernere から答えがありません"));
    }
    std::string stopped;
    std::jthread asking([&] {
        const server::Turn::Hold hold(venue.turn);
        stopped = failure_of([&] { venue.link.command("identity", "roster", Json::object(), 60s); });
    });
    while (fake.taken().empty()) std::this_thread::sleep_for(5ms);
    {
        const server::Turn::Hold hold(venue.turn); // 待つ間は、ほかの要求に答えられる
    }
    venue.link.stop();
    asking.join();
    LAPILLI_CHECK(stopped != "ok");
    const server::Turn::Hold hold(venue.turn);
    LAPILLI_CHECK_EQ(failure_of([&] { venue.link.command("identity", "roster", Json::object(), 60s); }), "Cernere との接続が開いていません");
}
