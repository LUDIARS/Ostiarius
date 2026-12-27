// Domain: process-chain
#include "chain/chain_records.hpp"

namespace ostiarius::chain {

namespace sq = lapilli::sqlite;

namespace {

sq::Database open_alone(const std::filesystem::path& path) {
    if (path.has_parent_path()) std::filesystem::create_directories(path.parent_path());
    sq::OpenOptions options;
    options.create = true;
    options.busy_timeout_ms = 0;
    const auto u8 = path.u8string();
    auto db = sq::Database::open(std::string(u8.begin(), u8.end()), options);
    // 一度書いた後は、閉じるかプロセスが落ちるまで、ファイルの lock を手放さない。
    db.exec("PRAGMA locking_mode = EXCLUSIVE");
    db.exec("BEGIN EXCLUSIVE");
    db.exec(R"SQL(CREATE TABLE IF NOT EXISTS chain_records (
        service TEXT NOT NULL, chain TEXT NOT NULL, call TEXT NOT NULL, record TEXT NOT NULL,
        PRIMARY KEY (service, chain, call)))SQL");
    db.exec("COMMIT");
    return db;
}

std::optional<portus::ChainRecord> read_record(const std::string& text) {
    try {
        return portus::parse_chain_record(portus::Json::parse(text)).value;
    } catch (const portus::JsonError&) {
        return std::nullopt;
    }
}

} // namespace

ChainRecords::ChainRecords(const std::filesystem::path& path) : db_(open_alone(path)) {}

ChainRecords::Loaded ChainRecords::load() {
    const std::lock_guard lock(mutex_);
    Loaded out;
    std::vector<portus::ChainKey> unreadable;
    db_.prepare("SELECT service, chain, call, record FROM chain_records").for_each([&](const sq::Statement& row) {
        if (auto record = read_record(row.column_text(3))) {
            out.records.push_back(std::move(*record));
        } else {
            unreadable.push_back({row.column_text(0), row.column_text(1), row.column_text(2)});
        }
    });
    auto remove = db_.prepare("DELETE FROM chain_records WHERE service = ? AND chain = ? AND call = ?");
    for (const auto& key : unreadable) {
        remove.bind_all(key.service, key.chain, key.call).run();
        ++out.dropped;
    }
    return out;
}

void ChainRecords::save(const portus::ChainRecord& record) {
    const std::lock_guard lock(mutex_);
    db_.prepare(R"SQL(INSERT INTO chain_records (service, chain, call, record) VALUES (?, ?, ?, ?)
        ON CONFLICT (service, chain, call) DO UPDATE SET record = excluded.record)SQL")
        .bind_all(record.key.service, record.key.chain, record.key.call, portus::to_json(record).dump())
        .run();
}

void ChainRecords::forget(const portus::ChainKey& key) {
    const std::lock_guard lock(mutex_);
    db_.prepare("DELETE FROM chain_records WHERE service = ? AND chain = ? AND call = ?").bind_all(key.service, key.chain, key.call).run();
}

} // namespace ostiarius::chain
