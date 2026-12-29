#pragma once

#include "core/Types.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>

struct sqlite3;

namespace quantariat {

struct DbSummary {
    int64_t universeCount = 0;
    int64_t barCount = 0;
    int64_t newsCount = 0;
    int64_t evaluationCount = 0;
    int64_t llmRunCount = 0;
    int64_t openPositionCount = 0;
    int64_t tradeCount = 0;
    int64_t jobCount = 0;
    LedgerState ledger;
};

class SqliteDatabase {
public:
    explicit SqliteDatabase(const std::string& dbPath);
    ~SqliteDatabase();

    SqliteDatabase(const SqliteDatabase&) = delete;
    SqliteDatabase& operator=(const SqliteDatabase&) = delete;
    SqliteDatabase(SqliteDatabase&&) noexcept;
    SqliteDatabase& operator=(SqliteDatabase&&) noexcept;

    void exec(const std::string& sql);
    void transaction(const std::function<void()>& fn);
    void initSchema(double startingCash, const std::string& activeMode);

    DbSummary summary();
    int64_t countRows(const std::string& tableName);
    int64_t pruneOldEvaluations(int keepDays = 14);
    const std::string& path() const { return path_; }
    sqlite3* rawHandle() const { return db_; }
    std::unique_lock<std::recursive_mutex> lock() const {
        return std::unique_lock<std::recursive_mutex>(*mutex_);
    }

private:
    std::string path_;
    sqlite3* db_ = nullptr;
    mutable std::unique_ptr<std::recursive_mutex> mutex_;
};

}  // namespace quantariat
