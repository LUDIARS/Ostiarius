// Domain: native-runtime
#pragma once
// Node 版はイベントループ 1 本で動くので、`await` と `await` の間に他の要求が割り込まない。C++ 版は同じ性質を
// 1 つの実行権で保つ: ハンドラと定期処理は Turn を持って動き、外部への HTTP を待つ間だけ手放す。
// 状態を持つ部品 (セッション・nonce・busy の集合) は、この前提で Node 版と同じ順序になる。

#include <mutex>

namespace ostiarius::server {

// Thread-safety: thread-safe。再入はできない (Hold を持ったまま同じスレッドで Hold を作らない)。Release は Hold を持つスレッドだけが作る。
class Turn {
public:
    /** 実行権を取る。 */
    class Hold {
    public:
        explicit Hold(Turn& turn) : lock_(turn.mutex_) {}

    private:
        std::unique_lock<std::mutex> lock_;
    };

    /** 持っている実行権を、この変数の寿命のあいだ手放す (`await` に当たる)。 */
    class Release {
    public:
        explicit Release(Turn& turn) : turn_(turn) { turn_.mutex_.unlock(); }
        ~Release() { turn_.mutex_.lock(); }
        Release(const Release&) = delete;
        Release& operator=(const Release&) = delete;

    private:
        Turn& turn_;
    };

private:
    std::mutex mutex_;
};

} // namespace ostiarius::server
