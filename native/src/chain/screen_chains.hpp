// Domain: process-chain
#pragma once
// 画面から始めるチェーン (AIFormat protocol/chain-carriage.md「画面: HTTPS」)。始めた要求には規定時間で答え、仕事は別のスレッドで続ける。
// 受付・期限・保持・続きの読み取りは Celeritas の ChainService が持つ。ここは、記録の置き場、仕事を動かすスレッド、HTTP の応答の形を受け持つ。
// 操作ごとの段は ScreenChain で足す。

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "lapilli/json.hpp"
#include "portus/chain_host.hpp"
#include "server/message.hpp"
#include "server/turn.hpp"

namespace ostiarius::chain {

/** この仕事は、もう続けない (失敗を記録した、期限が過ぎた、止めている)。仕事の中で捕まえない。 */
struct ChainStopped {};

/** 動いている 1 つのチェーン。根の下に段を足して進める。実行権を持てば、仕事の中で作った別のスレッドからも呼べる。 */
class ChainRun {
public:
    virtual ~ChainRun() = default;
    /** 根の下に段を足し、その番号を返す。after は待つ段の番号。 */
    virtual std::string add(const std::string& name, const std::string& after = {}) = 0;
    /** 失敗しても、ほかの段と根を続ける段を足す。 */
    virtual std::string add_optional(const std::string& name, const std::string& after = {}) = 0;
    /** 段を始める。始めたことを保存してから戻る (待つ間は実行権を手放す)。もう始めてはいけなければ ChainStopped。 */
    virtual void start(const std::string& step) = 0;
    virtual void done(const std::string& step, portus::UnitEffect effect, const std::optional<lapilli::Json>& result = std::nullopt) = 0;
    /** 段の失敗を記録して、仕事を終える。 */
    [[noreturn]] void fail(const std::string& step, const portus::ChainProblem& problem, portus::UnitEffect effect) {
        record_failure(step, problem, effect);
        throw ChainStopped();
    }

private:
    virtual void record_failure(const std::string& step, const portus::ChainProblem& problem, portus::UnitEffect effect) = 0;
};

/** ログイン前の画面が、始めたチェーンの続きを読むための鍵を送る header。 */
inline constexpr std::string_view kChainKeyHeader = "x-ostiarius-chain-key";
/** 鍵 (32 byte の base64url、43 文字) から、記録に残す持ち主を作る。鍵そのものは残さない。無いか形が違えば nullopt。 */
std::optional<std::string> owner_of_chain_key(const std::optional<std::string>& key);

struct ScreenChain {
    /** API の定義に書いた宣言。operation は、一度使ったら別の意味に使わない番号。 */
    portus::ChainOperation declaration;
    /** 項目と権限を確かめる。断るなら、その理由。まだ何も変えない。 */
    std::function<std::optional<portus::ChainError>(const std::string& owner, const lapilli::Json& fields)> check;
    /** 段を進め、根の結果を返す。実行権を持って呼ばれる。 */
    std::function<lapilli::Json(ChainRun& run, const std::string& owner, const lapilli::Json& fields)> work;
};

struct ScreenChainsOptions {
    std::filesystem::path records;
    /** 複数のスレッドから呼ばれる。 */
    std::function<void(const std::string& line)> log;
    /** 同時に進める数。 */
    std::size_t max_active = 16;
};

// Thread-safety: thread-safe (add は open の前だけ)。start・read・cancel は実行権を持って呼び、答えを待つ間だけ手放す。
class ScreenChains {
public:
    ScreenChains(ScreenChainsOptions options, server::Turn& turn);
    /** stop を呼び、動いている仕事の終わりを待つ。実行権を持って呼ばない。 */
    ~ScreenChains();
    ScreenChains(const ScreenChains&) = delete;
    ScreenChains& operator=(const ScreenChains&) = delete;

    void add(ScreenChain chain);
    /** 前の記録を戻して、受付を始める。置き場をほかのプロセスが開いていれば、次の要求でまた試し、それまでの要求は断る。 */
    void open();

    /** 本文がチェーンの要求か (最上位に ctx がある)。 */
    static bool is_chain_request(const std::optional<lapilli::Json>& body);
    /** owner は確かめた利用者か、owner_of_chain_key の値。無ければ断る。 */
    server::Response start(std::uint16_t operation, const std::string& body, const std::optional<std::string>& owner);
    /** query は、復号していない文字列。 */
    server::Response read(std::string_view chain, std::string_view call, std::string_view query, const std::optional<std::string>& owner);
    server::Response cancel(std::string_view chain, std::string_view call, std::string_view body, const std::optional<std::string>& owner);

    /** 新しい要求を断り、待っている要求に答え、動いている仕事に次の段を始めさせない。途中のチェーンは、次の起動で interrupted になる。 */
    void stop();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace ostiarius::chain
