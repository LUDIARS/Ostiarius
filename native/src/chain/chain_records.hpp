// Domain: process-chain
#pragma once
// 再起動の後も残すチェーンの記録。施設の正本の DB とは分けた SQLite のファイル 1 つに置く (Node 版と形を合わせる DB にも、
// 施設内バックアップにも入れない)。開いている間は、ほかのプロセスに開かせない。

#include <filesystem>
#include <mutex>
#include <string>
#include <vector>

#include "lapilli/sqlite.hpp"
#include "portus/chain_host.hpp"

namespace ostiarius::chain {

// Thread-safety: thread-safe。公開の関数は 1 つの mutex で順に動く。
class ChainRecords {
public:
    /** 開いて、自分だけのものにする。ほかのプロセスが開いていれば lapilli::sqlite::Error。 */
    explicit ChainRecords(const std::filesystem::path& path);

    struct Loaded {
        std::vector<portus::ChainRecord> records;
        /** 読めないので消した数。 */
        std::size_t dropped = 0;
    };
    Loaded load();
    /** 同じチェーンの前の記録を置き換える。 */
    void save(const portus::ChainRecord& record);
    void forget(const portus::ChainKey& key);

private:
    std::mutex mutex_;
    lapilli::sqlite::Database db_;
};

} // namespace ostiarius::chain
