// Domain: process-chain
#include "chain/screen_chains.hpp"

#include <algorithm>
#include <celeritas/chain_service.hpp>
#include <chrono>
#include <condition_variable>
#include <future>
#include <map>
#include <mutex>
#include <set>
#include <vector>

#include "chain/chain_records.hpp"
#include "lapilli/crypto.hpp"
#include "portus/chain_json.hpp"
#include "portus/thread_pool.hpp"

namespace ostiarius::chain {

using lapilli::Json;
using portus::ChainChange;
using portus::ChainError;
using portus::ChainKey;
using portus::ChainTree;
using portus::UnitEffect;

namespace {

/** 段を始める前に、保存を待つ上限。 */
constexpr std::chrono::seconds kSaveWait{10};

portus::Json to_chain_value(const Json& value) { return portus::Json::parse(lapilli::json::stringify(value)); }

server::Response to_response(portus::ChainHttpAnswer answer) {
    server::Response out;
    out.status = answer.status;
    out.body = std::move(answer.body);
    out.set("content-type", "application/json").set("cache-control", "no-store");
    return out;
}

server::Response refuse(ChainError error) { return to_response(portus::chain_http_refusal(error)); }

bool has_failed_step(const ChainTree& tree) {
    const auto trace = tree.envelope().trace;
    return std::any_of(trace.begin(), trace.end(), [&tree](const portus::ChainUnit& row) {
        return row.unit != tree.call() && row.status == portus::UnitStatus::failed;
    });
}

/** どこまで保存したか。 */
// Thread-safety: thread-safe
class SavedMarks {
public:
    void mark(const ChainKey& key, std::uint64_t seq) {
        const std::lock_guard lock(mutex_);
        saved_[key] = seq;
        changed_.notify_all();
    }
    void forget(const ChainKey& key) {
        const std::lock_guard lock(mutex_);
        saved_.erase(key);
    }
    void close() {
        const std::lock_guard lock(mutex_);
        is_closed_ = true;
        changed_.notify_all();
    }
    bool is_closed() {
        const std::lock_guard lock(mutex_);
        return is_closed_;
    }
    /** 保存できないまま待ちきるか、閉じたら偽。 */
    bool wait(const ChainKey& key, std::uint64_t seq) {
        std::unique_lock lock(mutex_);
        const auto is_saved = [&] {
            const auto found = saved_.find(key);
            return found != saved_.end() && found->second >= seq;
        };
        changed_.wait_for(lock, kSaveWait, [&] { return is_closed_ || is_saved(); });
        return !is_closed_ && is_saved();
    }

private:
    std::mutex mutex_;
    std::condition_variable changed_;
    std::map<ChainKey, std::uint64_t> saved_;
    bool is_closed_ = false;
};

} // namespace

std::optional<std::string> owner_of_chain_key(const std::optional<std::string>& key) {
    constexpr std::size_t kKeyBytes = 32;
    if (!key) return std::nullopt;
    const auto bytes = lapilli::crypto::base64url_decode(*key);
    if (!bytes || bytes->size() != kKeyBytes) return std::nullopt;
    return "key:" + lapilli::crypto::base64url_encode(lapilli::crypto::sha256_raw(*bytes));
}

struct ScreenChains::Impl {
    class Run;

    Impl(ScreenChainsOptions given, server::Turn& given_turn)
        : options(std::move(given)), turn(given_turn), service(service_options()), workers(options.max_active) {}

    celeritas::ChainServiceOptions service_options() {
        celeritas::ChainServiceOptions out;
        out.host.max_active = options.max_active;
        out.host.max_active_per_service = options.max_active;
        out.save = [this](const portus::ChainRecord& record) { return save(record); };
        out.forget = [this](const ChainKey& key) {
            marks.forget(key);
            records->forget(key);
        };
        out.log = options.log;
        return out;
    }
    bool save(const portus::ChainRecord& record) {
        try {
            records->save(record);
        } catch (const lapilli::sqlite::Error& error) {
            options.log(std::string("[ostiarius] チェーンの記録を書けない: ") + error.what());
            return false;
        }
        marks.mark(record.key, record.envelope.seq);
        return true;
    }

    celeritas::ChainEntrance entrance(const ScreenChain& chain);
    void perform(const ScreenChain& chain, const ChainKey& key, const std::string& owner, const Json& fields);
    bool open_records();
    server::Response ask(const std::optional<std::string>& owner, const std::function<void(const std::string&, celeritas::ScreenAnswer)>& send);

    const ScreenChainsOptions options;
    server::Turn& turn;
    std::vector<ScreenChain> chains; // open の後は変えない
    SavedMarks marks;
    std::mutex open_mutex;
    bool is_open = false;
    std::unique_ptr<ChainRecords> records; // is_open になる前に入れ、その後は変えない
    celeritas::ChainService service;
    portus::ThreadPool workers; // 最後に作り、最初に止める (仕事は、ほかの全部を使う)
};

class ScreenChains::Impl::Run final : public ChainRun {
public:
    Run(Impl& impl, const ChainKey& key, bool is_durable) : impl_(impl), key_(key), is_durable_(is_durable) {}

    /** 始めて、まだ終わりを記録していない段。 */
    [[nodiscard]] const std::set<std::string>& running() const { return running_; }

    std::string add(const std::string& name, const std::string& after) override { return add(name, after, true); }
    std::string add_optional(const std::string& name, const std::string& after) override { return add(name, after, false); }
    std::string add(const std::string& name, const std::string& after, bool is_required) {
        std::string unit;
        change([&](ChainTree& tree, std::int64_t now) {
            portus::UnitSpec spec;
            spec.name = name;
            spec.after = after;
            spec.required = is_required;
            auto added = tree.add(key_.call, spec, now);
            unit = std::move(added.unit);
            return added.change;
        });
        return unit;
    }
    void start(const std::string& step) override {
        std::uint64_t seq = 0;
        change([&](ChainTree& tree, std::int64_t now) {
            const auto result = tree.start(step, now);
            seq = tree.seq();
            return result;
        });
        if (step != key_.call) running_.insert(step);
        bool is_saved = !is_durable_;
        if (is_durable_) {
            const server::Turn::Release release(impl_.turn);
            is_saved = impl_.marks.wait(key_, seq);
        }
        if (!is_saved) fail(step, {"storage-unavailable", true, std::nullopt}, UnitEffect::none);
    }
    // 期限で先に閉じた木には、終わりの知らせが入らない。それで正しいので、入ったかは見ない。
    void done(const std::string& step, UnitEffect effect, const std::optional<Json>& result) override {
        running_.erase(step);
        impl_.service.advance(key_, [&](ChainTree& tree, std::int64_t now) {
            if (result && tree.set_result(step, to_chain_value(*result)) != ChainChange::ok) {
                (void)tree.fail(step, {"internal-error", false, std::nullopt}, effect, now); // チェーンに載せられない値 (小数、大きすぎる値)
                return;
            }
            (void)tree.finish(step, now, effect);
        });
    }

private:
    void record_failure(const std::string& step, const portus::ChainProblem& problem, UnitEffect effect) override {
        running_.erase(step);
        // 止めている間は書かない。途中のまま残し、次の起動で interrupted にする。
        if (impl_.marks.is_closed()) return;
        impl_.service.advance(key_, [&](ChainTree& tree, std::int64_t now) { (void)tree.fail(step, problem, effect, now); });
    }
    void change(const std::function<ChainChange(ChainTree&, std::int64_t)>& edit) {
        auto result = ChainChange::no_unit;
        if (!impl_.marks.is_closed()) {
            impl_.service.advance(key_, [&](ChainTree& tree, std::int64_t now) { result = edit(tree, now); });
        }
        if (result != ChainChange::ok) throw ChainStopped();
    }

    Impl& impl_;
    const ChainKey& key_;
    const bool is_durable_;
    std::set<std::string> running_;
};

celeritas::ChainEntrance ScreenChains::Impl::entrance(const ScreenChain& chain) {
    celeritas::ChainEntrance out;
    out.declaration = chain.declaration;
    out.open_to = celeritas::OpenTo::Screens;
    out.check = [&chain](const celeritas::Request& request) -> std::optional<celeritas::Refusal> {
        const auto error = chain.check(request.caller.subject.value_or(""), Json::parse(request.params.dump()));
        if (!error) return std::nullopt;
        return celeritas::Refusal{.code = static_cast<std::uint16_t>(*error)};
    };
    out.begin = [this, &chain](const ChainKey& key, const celeritas::Request& request) {
        const bool is_queued = workers.submit([this, &chain, key, owner = request.caller.subject.value_or(""), fields = Json::parse(request.params.dump())] {
            perform(chain, key, owner, fields);
        });
        if (!is_queued) throw std::runtime_error("no worker for a chain");
    };
    return out;
}

void ScreenChains::Impl::perform(const ScreenChain& chain, const ChainKey& key, const std::string& owner, const Json& fields) {
    const server::Turn::Hold hold(turn);
    Run run(*this, key, chain.declaration.durable);
    std::optional<portus::Json> data;
    try {
        run.start(key.call);
        data = to_chain_value(chain.work(run, owner, fields));
    } catch (const ChainStopped&) {
        data.reset();
    } catch (const std::exception& error) {
        options.log("[ostiarius] チェーン " + chain.declaration.root_name + " で例外: " + error.what());
    }
    if (marks.is_closed()) return;
    service.advance(key, [&](ChainTree& tree, std::int64_t now) {
        if (tree.finished()) return;
        if (data && tree.set_data(std::move(*data), now) == ChainChange::ok) {
            (void)tree.finish(key.call, now);
            return;
        }
        const portus::ChainProblem broken{"internal-error", false, std::nullopt};
        for (const auto& step : run.running()) (void)tree.fail(step, broken, UnitEffect::unknown, now);
        if (has_failed_step(tree)) {
            (void)tree.finish(key.call, now); // 段の失敗が、根へ伝わる
        } else {
            (void)tree.fail(key.call, broken, UnitEffect::unknown, now);
        }
    });
}

bool ScreenChains::Impl::open_records() {
    const std::lock_guard lock(open_mutex);
    if (is_open) return true;
    ChainRecords::Loaded loaded;
    try {
        records = std::make_unique<ChainRecords>(options.records);
        loaded = records->load();
    } catch (const std::exception& error) {
        records.reset();
        options.log(std::string("[ostiarius] チェーンの記録を開けないので、チェーンの要求を断る: ") + error.what());
        return false;
    }
    for (const auto& record : loaded.records) {
        const auto chain = std::find_if(chains.begin(), chains.end(), [&record](const ScreenChain& one) { return one.declaration.operation == record.operation; });
        if (chain != chains.end() && service.restore(record, chain->declaration)) continue;
        records->forget(record.key);
        ++loaded.dropped;
    }
    if (loaded.dropped > 0) options.log("[ostiarius] 使えないチェーンの記録を " + std::to_string(loaded.dropped) + " 件消した");
    is_open = true;
    return true;
}

server::Response ScreenChains::Impl::ask(const std::optional<std::string>& owner,
                                         const std::function<void(const std::string&, celeritas::ScreenAnswer)>& send) {
    if (!owner || owner->empty()) return refuse(ChainError::unauthenticated);
    if (!open_records()) return refuse(ChainError::unavailable);
    const auto given = std::make_shared<std::promise<portus::ChainHttpAnswer>>();
    auto answer = given->get_future();
    send(*owner, [given](portus::ChainHttpAnswer&& value) { given->set_value(std::move(value)); });
    const server::Turn::Release release(turn);
    return to_response(answer.get());
}

ScreenChains::ScreenChains(ScreenChainsOptions options, server::Turn& turn) : impl_(std::make_unique<Impl>(std::move(options), turn)) {}

ScreenChains::~ScreenChains() { stop(); }

void ScreenChains::add(ScreenChain chain) { impl_->chains.push_back(std::move(chain)); }

void ScreenChains::open() {
    std::vector<celeritas::ChainEntrance> entrances;
    entrances.reserve(impl_->chains.size());
    for (const auto& chain : impl_->chains) entrances.push_back(impl_->entrance(chain));
    // 画面だけに開くので、サービス間の接続に足す操作は使わない。
    (void)impl_->service.operations(std::move(entrances));
    impl_->open_records();
}

bool ScreenChains::is_chain_request(const std::optional<Json>& body) { return server::field(body, "ctx") != nullptr; }

server::Response ScreenChains::start(std::uint16_t operation, const std::string& body, const std::optional<std::string>& owner) {
    return impl_->ask(owner, [&](const std::string& subject, celeritas::ScreenAnswer answer) {
        impl_->service.start_from_screen(operation, body, subject, std::move(answer));
    });
}

server::Response ScreenChains::read(std::string_view chain, std::string_view call, std::string_view query, const std::optional<std::string>& owner) {
    return impl_->ask(owner, [&](const std::string& subject, celeritas::ScreenAnswer answer) {
        impl_->service.read_from_screen(chain, call, query, subject, std::move(answer));
    });
}

server::Response ScreenChains::cancel(std::string_view chain, std::string_view call, std::string_view body, const std::optional<std::string>& owner) {
    return impl_->ask(owner, [&](const std::string& subject, celeritas::ScreenAnswer answer) {
        impl_->service.cancel_from_screen(chain, call, body, subject, std::move(answer));
    });
}

void ScreenChains::stop() {
    impl_->marks.close();
    impl_->service.stop();
}

} // namespace ostiarius::chain
