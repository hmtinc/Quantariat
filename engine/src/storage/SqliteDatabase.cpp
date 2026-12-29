#include "storage/SqliteDatabase.hpp"

#include <sqlite3.h>

#include <ctime>
#include <filesystem>
#include <stdexcept>

namespace quantariat {
namespace {

const char* kSchemaSql = R"SQL(
PRAGMA foreign_keys = ON;
PRAGMA journal_mode = WAL;

CREATE TABLE IF NOT EXISTS universe (
    ticker TEXT PRIMARY KEY,
    exchange TEXT NOT NULL,
    tier TEXT NOT NULL CHECK (tier IN ('hot', 'warm', 'cold')),
    avg_dollar_vol REAL NOT NULL DEFAULT 0.0,
    active INTEGER NOT NULL DEFAULT 1,
    last_polled_at INTEGER NOT NULL DEFAULT 0
);

CREATE TABLE IF NOT EXISTS bars (
    ticker TEXT NOT NULL,
    timeframe TEXT NOT NULL,
    bar_time INTEGER NOT NULL,
    open REAL NOT NULL,
    high REAL NOT NULL,
    low REAL NOT NULL,
    close REAL NOT NULL,
    volume REAL NOT NULL,
    PRIMARY KEY (ticker, timeframe, bar_time),
    FOREIGN KEY (ticker) REFERENCES universe(ticker) ON DELETE CASCADE
);

CREATE TABLE IF NOT EXISTS news (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    ticker TEXT NOT NULL,
    source TEXT NOT NULL,
    title TEXT NOT NULL,
    url TEXT NOT NULL UNIQUE,
    published_at INTEGER NOT NULL,
    fetched_at INTEGER NOT NULL,
    FOREIGN KEY (ticker) REFERENCES universe(ticker) ON DELETE CASCADE
);

CREATE TABLE IF NOT EXISTS evaluations (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    ticker TEXT NOT NULL,
    eval_time INTEGER NOT NULL,
    algo_id TEXT NOT NULL,
    score REAL NOT NULL,
    confidence REAL NOT NULL,
    verdict TEXT NOT NULL,
    consensus_pct REAL,
    gkyz_vol REAL,
    ou_half_life REAL,
    amihud_shock REAL,
    perm_entropy REAL,
    note TEXT,
    FOREIGN KEY (ticker) REFERENCES universe(ticker) ON DELETE CASCADE
);

CREATE INDEX IF NOT EXISTS idx_evaluations_ticker_time
    ON evaluations (ticker, eval_time DESC);

CREATE INDEX IF NOT EXISTS idx_evaluations_algo_ticker_id
    ON evaluations (algo_id, ticker, id DESC);

CREATE TABLE IF NOT EXISTS options_snapshots (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    ticker TEXT NOT NULL,
    provider TEXT NOT NULL,
    snapshot_time INTEGER NOT NULL,
    expiry_time INTEGER NOT NULL DEFAULT 0,
    underlying_price REAL NOT NULL DEFAULT 0.0,
    call_volume INTEGER NOT NULL DEFAULT 0,
    put_volume INTEGER NOT NULL DEFAULT 0,
    call_oi INTEGER NOT NULL DEFAULT 0,
    put_oi INTEGER NOT NULL DEFAULT 0,
    put_call_ratio REAL NOT NULL DEFAULT -1.0,
    atm_iv REAL NOT NULL DEFAULT -1.0,
    FOREIGN KEY (ticker) REFERENCES universe(ticker) ON DELETE CASCADE
);

CREATE INDEX IF NOT EXISTS idx_options_ticker_time
    ON options_snapshots (ticker, snapshot_time DESC);

CREATE TABLE IF NOT EXISTS llm_runs (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    run_time INTEGER NOT NULL,
    mode TEXT NOT NULL,
    providers TEXT NOT NULL,
    prompt_text TEXT NOT NULL,
    responses_json TEXT NOT NULL,
    decisions_json TEXT NOT NULL,
    cash_snapshot REAL NOT NULL
);

CREATE TABLE IF NOT EXISTS ledger_state (
    id INTEGER PRIMARY KEY CHECK (id = 1),
    active_mode TEXT NOT NULL,
    cash_available REAL NOT NULL,
    equity_total REAL NOT NULL,
    last_broker_sync_at INTEGER NOT NULL DEFAULT 0,
    last_sync_drift REAL NOT NULL DEFAULT 0.0
);

CREATE TABLE IF NOT EXISTS positions (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    ticker TEXT NOT NULL,
    broker TEXT NOT NULL,
    qty REAL NOT NULL,
    avg_entry REAL NOT NULL,
    opened_at INTEGER NOT NULL,
    stop_price REAL,
    target_price REAL,
    status TEXT NOT NULL CHECK (status IN ('open', 'closed')),
    FOREIGN KEY (ticker) REFERENCES universe(ticker)
);

CREATE TABLE IF NOT EXISTS trades (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    position_id INTEGER,
    llm_run_id INTEGER,
    ticker TEXT NOT NULL,
    broker TEXT NOT NULL,
    is_paper INTEGER NOT NULL DEFAULT 1,
    side TEXT NOT NULL CHECK (side IN ('buy', 'sell')),
    qty REAL NOT NULL,
    price REAL NOT NULL,
    fee_slippage REAL NOT NULL DEFAULT 0.0,
    reason TEXT NOT NULL,
    executed_at INTEGER NOT NULL,
    FOREIGN KEY (position_id) REFERENCES positions(id),
    FOREIGN KEY (llm_run_id) REFERENCES llm_runs(id),
    FOREIGN KEY (ticker) REFERENCES universe(ticker)
);

CREATE TABLE IF NOT EXISTS jobs (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    job_name TEXT NOT NULL,
    pid INTEGER,
    started_at INTEGER NOT NULL,
    finished_at INTEGER,
    exit_code INTEGER,
    status TEXT NOT NULL CHECK (status IN ('running', 'ok', 'error', 'killed')),
    summary TEXT
);
)SQL";

}  // namespace

SqliteDatabase::SqliteDatabase(const std::string& dbPath)
    : path_(dbPath), mutex_(std::make_unique<std::recursive_mutex>()) {
    std::filesystem::path p(dbPath);
    if (p.has_parent_path()) {
        std::error_code ec;
        std::filesystem::create_directories(p.parent_path(), ec);
        if (ec) {
            throw std::runtime_error("Failed to create DB directory " +
                                     p.parent_path().string() + ": " + ec.message());
        }
    }

    int rc = sqlite3_open(dbPath.c_str(), &db_);
    if (rc != SQLITE_OK) {
        std::string msg = db_ ? sqlite3_errmsg(db_) : "unknown error";
        if (db_) {
            sqlite3_close(db_);
            db_ = nullptr;
        }
        throw std::runtime_error("Failed to open SQLite DB " + dbPath + ": " + msg);
    }

    sqlite3_busy_timeout(db_, 15000);
}

SqliteDatabase::~SqliteDatabase() {
    if (db_) {
        sqlite3_close(db_);
        db_ = nullptr;
    }
}

SqliteDatabase::SqliteDatabase(SqliteDatabase&& other) noexcept
    : path_(std::move(other.path_)), db_(other.db_), mutex_(std::move(other.mutex_)) {
    other.db_ = nullptr;
}

SqliteDatabase& SqliteDatabase::operator=(SqliteDatabase&& other) noexcept {
    if (this != &other) {
        if (db_) sqlite3_close(db_);
        path_ = std::move(other.path_);
        db_ = other.db_;
        mutex_ = std::move(other.mutex_);
        other.db_ = nullptr;
    }
    return *this;
}

void SqliteDatabase::exec(const std::string& sql) {
    char* errMsg = nullptr;
    int rc = sqlite3_exec(db_, sql.c_str(), nullptr, nullptr, &errMsg);
    if (rc != SQLITE_OK) {
        std::string msg = errMsg ? errMsg : sqlite3_errmsg(db_);
        sqlite3_free(errMsg);
        throw std::runtime_error("SQLite error: " + msg);
    }
}

void SqliteDatabase::transaction(const std::function<void()>& fn) {
    exec("BEGIN IMMEDIATE TRANSACTION;");
    try {
        fn();
        exec("COMMIT;");
    } catch (...) {
        try {
            exec("ROLLBACK;");
        } catch (...) {
        }
        throw;
    }
}

void SqliteDatabase::initSchema(double startingCash, const std::string& activeMode) {
    exec(kSchemaSql);

    const char* insertSql =
        "INSERT OR IGNORE INTO ledger_state "
        "(id, active_mode, cash_available, equity_total, last_broker_sync_at, last_sync_drift) "
        "VALUES (1, ?, ?, ?, 0, 0.0);";

    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, insertSql, -1, &stmt, nullptr) != SQLITE_OK) {
        throw std::runtime_error(std::string("SQLite prepare failed: ") + sqlite3_errmsg(db_));
    }

    sqlite3_bind_text(stmt, 1, activeMode.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_double(stmt, 2, startingCash);
    sqlite3_bind_double(stmt, 3, startingCash);

    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE) {
        throw std::runtime_error(std::string("SQLite step failed: ") + sqlite3_errmsg(db_));
    }
}

int64_t SqliteDatabase::countRows(const std::string& tableName) {
    const std::string sql = "SELECT COUNT(*) FROM " + tableName + ";";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql.c_str(), -1, &stmt, nullptr) != SQLITE_OK) {
        throw std::runtime_error(std::string("SQLite prepare failed: ") + sqlite3_errmsg(db_));
    }
    int64_t count = 0;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        count = sqlite3_column_int64(stmt, 0);
    }
    sqlite3_finalize(stmt);
    return count;
}

int64_t SqliteDatabase::pruneOldEvaluations(int keepDays) {
    if (keepDays <= 0) return 0;
    const int64_t cutoff = static_cast<int64_t>(std::time(nullptr)) -
                           static_cast<int64_t>(keepDays) * 86400LL;
    const std::string sql =
        "DELETE FROM evaluations "
        "WHERE eval_time < " + std::to_string(cutoff) + " "
        "AND id NOT IN (SELECT MAX(id) FROM evaluations GROUP BY ticker, algo_id);";
    exec(sql);
    return static_cast<int64_t>(sqlite3_changes(db_));
}

DbSummary SqliteDatabase::summary() {
    DbSummary s;
    s.universeCount = countRows("universe");
    s.barCount = countRows("bars");
    s.newsCount = countRows("news");
    s.evaluationCount = countRows("evaluations");
    s.llmRunCount = countRows("llm_runs");
    s.tradeCount = countRows("trades");
    s.jobCount = countRows("jobs");

    // Open positions only
    {
        const char* sql = "SELECT COUNT(*) FROM positions WHERE status = 'open';";
        sqlite3_stmt* stmt = nullptr;
        if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) == SQLITE_OK) {
            if (sqlite3_step(stmt) == SQLITE_ROW) {
                s.openPositionCount = sqlite3_column_int64(stmt, 0);
            }
            sqlite3_finalize(stmt);
        }
    }

    // Singleton ledger state
    {
        const char* sql =
            "SELECT active_mode, cash_available, equity_total, last_broker_sync_at, last_sync_drift "
            "FROM ledger_state WHERE id = 1;";
        sqlite3_stmt* stmt = nullptr;
        if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) == SQLITE_OK) {
            if (sqlite3_step(stmt) == SQLITE_ROW) {
                const unsigned char* modeText = sqlite3_column_text(stmt, 0);
                if (modeText) {
                    s.ledger.activeMode = reinterpret_cast<const char*>(modeText);
                }
                s.ledger.cashAvailable = sqlite3_column_double(stmt, 1);
                s.ledger.equityTotal = sqlite3_column_double(stmt, 2);
                s.ledger.lastBrokerSyncAt = sqlite3_column_int64(stmt, 3);
                s.ledger.lastSyncDrift = sqlite3_column_double(stmt, 4);
            }
            sqlite3_finalize(stmt);
        }
    }

    return s;
}

}  // namespace quantariat
