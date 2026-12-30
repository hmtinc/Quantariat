#include "storage/Repositories.hpp"

#include <sqlite3.h>

#include <algorithm>
#include <stdexcept>

namespace quantariat {
namespace {

std::string colText(sqlite3_stmt* stmt, int col) {
    const unsigned char* txt = sqlite3_column_text(stmt, col);
    return txt ? reinterpret_cast<const char*>(txt) : std::string();
}

TickerTier parseTier(const std::string& s) {
    if (s == "hot") return TickerTier::Hot;
    if (s == "warm") return TickerTier::Warm;
    return TickerTier::Cold;
}

void checkPrepare(sqlite3* db, int rc) {
    if (rc != SQLITE_OK) {
        throw std::runtime_error(std::string("SQLite prepare failed: ") + sqlite3_errmsg(db));
    }
}

void checkStepDone(sqlite3* db, sqlite3_stmt* stmt, int rc) {
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE) {
        throw std::runtime_error(std::string("SQLite step failed: ") + sqlite3_errmsg(db));
    }
}

}  // namespace

void UniverseRepo::upsert(const UniverseEntry& e) {
    sqlite3* db = db_.rawHandle();
    const char* sql =
        "INSERT INTO universe (ticker, exchange, tier, avg_dollar_vol, active, last_polled_at) "
        "VALUES (?, ?, ?, ?, ?, ?) "
        "ON CONFLICT(ticker) DO UPDATE SET "
        "exchange=excluded.exchange, tier=excluded.tier, avg_dollar_vol=excluded.avg_dollar_vol, "
        "active=excluded.active, last_polled_at=excluded.last_polled_at;";
    sqlite3_stmt* stmt = nullptr;
    checkPrepare(db, sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr));
    const std::string tierStr = toString(e.tier);
    sqlite3_bind_text(stmt, 1, e.ticker.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, e.exchange.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, tierStr.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_double(stmt, 4, e.avgDollarVol);
    sqlite3_bind_int(stmt, 5, e.active ? 1 : 0);
    sqlite3_bind_int64(stmt, 6, e.lastPolledAt);
    checkStepDone(db, stmt, sqlite3_step(stmt));
}

void UniverseRepo::setActive(const std::string& ticker, bool active) {
    sqlite3* db = db_.rawHandle();
    const char* sql = "UPDATE universe SET active = ? WHERE ticker = ?;";
    sqlite3_stmt* stmt = nullptr;
    checkPrepare(db, sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr));
    sqlite3_bind_int(stmt, 1, active ? 1 : 0);
    sqlite3_bind_text(stmt, 2, ticker.c_str(), -1, SQLITE_TRANSIENT);
    checkStepDone(db, stmt, sqlite3_step(stmt));
}

void UniverseRepo::deactivateAll() {
    db_.exec("UPDATE universe SET active = 0;");
}

std::vector<UniverseEntry> UniverseRepo::listByTier(TickerTier tier, int limit) {
    sqlite3* db = db_.rawHandle();
    const char* sql =
        "SELECT ticker, exchange, tier, avg_dollar_vol, active, last_polled_at "
        "FROM universe WHERE active = 1 AND tier = ? "
        "ORDER BY avg_dollar_vol DESC LIMIT ?;";
    sqlite3_stmt* stmt = nullptr;
    checkPrepare(db, sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr));
    const std::string tierStr = toString(tier);
    sqlite3_bind_text(stmt, 1, tierStr.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt, 2, limit);

    std::vector<UniverseEntry> out;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        UniverseEntry e;
        e.ticker = colText(stmt, 0);
        e.exchange = colText(stmt, 1);
        e.tier = parseTier(colText(stmt, 2));
        e.avgDollarVol = sqlite3_column_double(stmt, 3);
        e.active = sqlite3_column_int(stmt, 4) != 0;
        e.lastPolledAt = sqlite3_column_int64(stmt, 5);
        out.push_back(std::move(e));
    }
    sqlite3_finalize(stmt);
    return out;
}

std::vector<UniverseEntry> UniverseRepo::listAllActive() {
    sqlite3* db = db_.rawHandle();
    const char* sql =
        "SELECT ticker, exchange, tier, avg_dollar_vol, active, last_polled_at "
        "FROM universe WHERE active = 1 ORDER BY avg_dollar_vol DESC;";
    sqlite3_stmt* stmt = nullptr;
    checkPrepare(db, sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr));

    std::vector<UniverseEntry> out;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        UniverseEntry e;
        e.ticker = colText(stmt, 0);
        e.exchange = colText(stmt, 1);
        e.tier = parseTier(colText(stmt, 2));
        e.avgDollarVol = sqlite3_column_double(stmt, 3);
        e.active = sqlite3_column_int(stmt, 4) != 0;
        e.lastPolledAt = sqlite3_column_int64(stmt, 5);
        out.push_back(std::move(e));
    }
    sqlite3_finalize(stmt);
    return out;
}

void BarRepo::upsertBatch(const std::string& ticker,
                          const std::string& timeframe,
                          const std::vector<Candle>& candles) {
    if (candles.empty()) return;
    db_.transaction([&]() {
        sqlite3* db = db_.rawHandle();
        const char* sql =
            "INSERT INTO bars (ticker, timeframe, bar_time, open, high, low, close, volume) "
            "VALUES (?, ?, ?, ?, ?, ?, ?, ?) "
            "ON CONFLICT(ticker, timeframe, bar_time) DO UPDATE SET "
            "open=excluded.open, high=excluded.high, low=excluded.low, "
            "close=excluded.close, volume=excluded.volume;";
        sqlite3_stmt* stmt = nullptr;
        checkPrepare(db, sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr));
        for (const auto& c : candles) {
            sqlite3_reset(stmt);
            sqlite3_clear_bindings(stmt);
            sqlite3_bind_text(stmt, 1, ticker.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(stmt, 2, timeframe.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_bind_int64(stmt, 3, c.t);
            sqlite3_bind_double(stmt, 4, c.o);
            sqlite3_bind_double(stmt, 5, c.h);
            sqlite3_bind_double(stmt, 6, c.l);
            sqlite3_bind_double(stmt, 7, c.c);
            sqlite3_bind_double(stmt, 8, c.v);
            if (sqlite3_step(stmt) != SQLITE_DONE) {
                std::string err = sqlite3_errmsg(db);
                sqlite3_finalize(stmt);
                throw std::runtime_error("BarRepo upsert failed: " + err);
            }
        }
        sqlite3_finalize(stmt);
    });
}

std::vector<Candle> BarRepo::getRecent(const std::string& ticker,
                                       const std::string& timeframe,
                                       int limit) {
    sqlite3* db = db_.rawHandle();
    const char* sql =
        "SELECT bar_time, open, high, low, close, volume FROM bars "
        "WHERE ticker = ? AND timeframe = ? "
        "ORDER BY bar_time DESC LIMIT ?;";
    sqlite3_stmt* stmt = nullptr;
    checkPrepare(db, sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr));
    sqlite3_bind_text(stmt, 1, ticker.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, timeframe.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt, 3, limit);

    std::vector<Candle> out;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        Candle c;
        c.t = sqlite3_column_int64(stmt, 0);
        c.o = sqlite3_column_double(stmt, 1);
        c.h = sqlite3_column_double(stmt, 2);
        c.l = sqlite3_column_double(stmt, 3);
        c.c = sqlite3_column_double(stmt, 4);
        c.v = sqlite3_column_double(stmt, 5);
        out.push_back(c);
    }
    sqlite3_finalize(stmt);
    std::reverse(out.begin(), out.end());
    return out;
}

std::vector<Candle> BarRepo::getRange(const std::string& ticker,
                                      const std::string& timeframe,
                                      int64_t fromUnix,
                                      int64_t toUnix) {
    sqlite3* db = db_.rawHandle();
    const char* sql =
        "SELECT bar_time, open, high, low, close, volume FROM bars "
        "WHERE ticker = ? AND timeframe = ? AND bar_time >= ? AND bar_time <= ? "
        "ORDER BY bar_time ASC;";
    sqlite3_stmt* stmt = nullptr;
    checkPrepare(db, sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr));
    sqlite3_bind_text(stmt, 1, ticker.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, timeframe.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(stmt, 3, fromUnix);
    sqlite3_bind_int64(stmt, 4, toUnix);

    std::vector<Candle> out;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        Candle c;
        c.t = sqlite3_column_int64(stmt, 0);
        c.o = sqlite3_column_double(stmt, 1);
        c.h = sqlite3_column_double(stmt, 2);
        c.l = sqlite3_column_double(stmt, 3);
        c.c = sqlite3_column_double(stmt, 4);
        c.v = sqlite3_column_double(stmt, 5);
        out.push_back(c);
    }
    sqlite3_finalize(stmt);
    return out;
}

void NewsRepo::insertIgnore(const Headline& h) {
    sqlite3* db = db_.rawHandle();
    if (h.ticker == "MARKET") {
        db_.exec(
            "INSERT OR IGNORE INTO universe (ticker, exchange, tier, avg_dollar_vol, active, last_polled_at) "
            "VALUES ('MARKET', 'MACRO', 'cold', 0, 0, 0);");
    }
    const char* sql =
        "INSERT OR IGNORE INTO news (ticker, source, title, url, published_at, fetched_at) "
        "VALUES (?, ?, ?, ?, ?, ?);";
    sqlite3_stmt* stmt = nullptr;
    checkPrepare(db, sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr));
    sqlite3_bind_text(stmt, 1, h.ticker.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, h.source.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, h.title.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 4, h.url.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(stmt, 5, h.publishedAt);
    sqlite3_bind_int64(stmt, 6, h.fetchedAt);
    checkStepDone(db, stmt, sqlite3_step(stmt));
}

std::vector<Headline> NewsRepo::listRecent(const std::string& ticker, int limit) {
    sqlite3* db = db_.rawHandle();
    const char* sql =
        "SELECT ticker, source, title, url, published_at, fetched_at "
        "FROM news WHERE ticker = ? ORDER BY published_at DESC LIMIT ?;";
    sqlite3_stmt* stmt = nullptr;
    checkPrepare(db, sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr));
    sqlite3_bind_text(stmt, 1, ticker.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt, 2, limit);

    std::vector<Headline> out;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        Headline h;
        h.ticker = colText(stmt, 0);
        h.source = colText(stmt, 1);
        h.title = colText(stmt, 2);
        h.url = colText(stmt, 3);
        h.publishedAt = sqlite3_column_int64(stmt, 4);
        h.fetchedAt = sqlite3_column_int64(stmt, 5);
        out.push_back(std::move(h));
    }
    sqlite3_finalize(stmt);
    return out;
}

std::vector<Headline> NewsRepo::listRecentStocks(int limit) {
    sqlite3* db = db_.rawHandle();
    const char* sql =
        "SELECT ticker, source, title, url, published_at, fetched_at "
        "FROM news WHERE ticker != 'MARKET' ORDER BY published_at DESC LIMIT ?;";
    sqlite3_stmt* stmt = nullptr;
    checkPrepare(db, sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr));
    sqlite3_bind_int(stmt, 1, limit);

    std::vector<Headline> out;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        Headline h;
        h.ticker = colText(stmt, 0);
        h.source = colText(stmt, 1);
        h.title = colText(stmt, 2);
        h.url = colText(stmt, 3);
        h.publishedAt = sqlite3_column_int64(stmt, 4);
        h.fetchedAt = sqlite3_column_int64(stmt, 5);
        out.push_back(std::move(h));
    }
    sqlite3_finalize(stmt);
    return out;
}

std::vector<Headline> NewsRepo::listAllRecent(int limit) {
    sqlite3* db = db_.rawHandle();
    const char* sql =
        "SELECT ticker, source, title, url, published_at, fetched_at "
        "FROM news ORDER BY published_at DESC LIMIT ?;";
    sqlite3_stmt* stmt = nullptr;
    checkPrepare(db, sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr));
    sqlite3_bind_int(stmt, 1, limit);

    std::vector<Headline> out;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        Headline h;
        h.ticker = colText(stmt, 0);
        h.source = colText(stmt, 1);
        h.title = colText(stmt, 2);
        h.url = colText(stmt, 3);
        h.publishedAt = sqlite3_column_int64(stmt, 4);
        h.fetchedAt = sqlite3_column_int64(stmt, 5);
        out.push_back(std::move(h));
    }
    sqlite3_finalize(stmt);
    return out;
}

void OptionsRepo::insert(const OptionsSnapshot& s) {
    sqlite3* db = db_.rawHandle();
    const char* sql =
        "INSERT INTO options_snapshots "
        "(ticker, provider, snapshot_time, expiry_time, underlying_price, "
        " call_volume, put_volume, call_oi, put_oi, put_call_ratio, atm_iv) "
        "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?);";
    sqlite3_stmt* stmt = nullptr;
    checkPrepare(db, sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr));
    sqlite3_bind_text(stmt, 1, s.ticker.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, s.provider.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(stmt, 3, s.snapshotTime);
    sqlite3_bind_int64(stmt, 4, s.expiryTime);
    sqlite3_bind_double(stmt, 5, s.underlyingPrice);
    sqlite3_bind_int64(stmt, 6, s.callVolume);
    sqlite3_bind_int64(stmt, 7, s.putVolume);
    sqlite3_bind_int64(stmt, 8, s.callOpenInterest);
    sqlite3_bind_int64(stmt, 9, s.putOpenInterest);
    sqlite3_bind_double(stmt, 10, s.putCallRatio);
    sqlite3_bind_double(stmt, 11, s.atmImpliedVol);
    checkStepDone(db, stmt, sqlite3_step(stmt));
}

std::optional<OptionsSnapshot> OptionsRepo::latestForTicker(const std::string& ticker) {
    sqlite3* db = db_.rawHandle();
    const char* sql =
        "SELECT ticker, provider, snapshot_time, expiry_time, underlying_price, "
        "       call_volume, put_volume, call_oi, put_oi, put_call_ratio, atm_iv "
        "FROM options_snapshots WHERE ticker = ? "
        "ORDER BY snapshot_time DESC, id DESC LIMIT 1;";
    sqlite3_stmt* stmt = nullptr;
    checkPrepare(db, sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr));
    sqlite3_bind_text(stmt, 1, ticker.c_str(), -1, SQLITE_TRANSIENT);

    std::optional<OptionsSnapshot> out;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        OptionsSnapshot s;
        s.ticker = colText(stmt, 0);
        s.provider = colText(stmt, 1);
        s.snapshotTime = sqlite3_column_int64(stmt, 2);
        s.expiryTime = sqlite3_column_int64(stmt, 3);
        s.underlyingPrice = sqlite3_column_double(stmt, 4);
        s.callVolume = sqlite3_column_int64(stmt, 5);
        s.putVolume = sqlite3_column_int64(stmt, 6);
        s.callOpenInterest = sqlite3_column_int64(stmt, 7);
        s.putOpenInterest = sqlite3_column_int64(stmt, 8);
        s.putCallRatio = sqlite3_column_double(stmt, 9);
        s.atmImpliedVol = sqlite3_column_double(stmt, 10);
        out = std::move(s);
    }
    sqlite3_finalize(stmt);
    return out;
}

std::vector<OptionsSnapshot> OptionsRepo::listLatest(int limit) {
    sqlite3* db = db_.rawHandle();
    const char* sql =
        "SELECT o.ticker, o.provider, o.snapshot_time, o.expiry_time, o.underlying_price, "
        "       o.call_volume, o.put_volume, o.call_oi, o.put_oi, o.put_call_ratio, o.atm_iv "
        "FROM options_snapshots o "
        "INNER JOIN ("
        "    SELECT ticker, MAX(id) AS max_id FROM options_snapshots GROUP BY ticker"
        ") latest ON o.id = latest.max_id "
        "ORDER BY (o.call_volume + o.put_volume) DESC, o.snapshot_time DESC LIMIT ?;";
    sqlite3_stmt* stmt = nullptr;
    checkPrepare(db, sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr));
    sqlite3_bind_int(stmt, 1, limit);

    std::vector<OptionsSnapshot> out;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        OptionsSnapshot s;
        s.ticker = colText(stmt, 0);
        s.provider = colText(stmt, 1);
        s.snapshotTime = sqlite3_column_int64(stmt, 2);
        s.expiryTime = sqlite3_column_int64(stmt, 3);
        s.underlyingPrice = sqlite3_column_double(stmt, 4);
        s.callVolume = sqlite3_column_int64(stmt, 5);
        s.putVolume = sqlite3_column_int64(stmt, 6);
        s.callOpenInterest = sqlite3_column_int64(stmt, 7);
        s.putOpenInterest = sqlite3_column_int64(stmt, 8);
        s.putCallRatio = sqlite3_column_double(stmt, 9);
        s.atmImpliedVol = sqlite3_column_double(stmt, 10);
        out.push_back(std::move(s));
    }
    sqlite3_finalize(stmt);
    return out;
}

void EvalRepo::insert(const std::string& ticker,
                      int64_t evalTime,
                      const std::string& algoId,
                      double score,
                      double confidence,
                      const std::string& verdict,
                      double consensusPct,
                      double gkyzVol,
                      double ouHalfLife,
                      double amihudShock,
                      double permEntropy,
                      const std::string& note) {
    sqlite3* db = db_.rawHandle();
    const char* sql =
        "INSERT INTO evaluations "
        "(ticker, eval_time, algo_id, score, confidence, verdict, consensus_pct, "
        " gkyz_vol, ou_half_life, amihud_shock, perm_entropy, note) "
        "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?);";
    sqlite3_stmt* stmt = nullptr;
    checkPrepare(db, sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr));
    sqlite3_bind_text(stmt, 1, ticker.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(stmt, 2, evalTime);
    sqlite3_bind_text(stmt, 3, algoId.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_double(stmt, 4, score);
    sqlite3_bind_double(stmt, 5, confidence);
    sqlite3_bind_text(stmt, 6, verdict.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_double(stmt, 7, consensusPct);
    sqlite3_bind_double(stmt, 8, gkyzVol);
    sqlite3_bind_double(stmt, 9, ouHalfLife);
    sqlite3_bind_double(stmt, 10, amihudShock);
    sqlite3_bind_double(stmt, 11, permEntropy);
    sqlite3_bind_text(stmt, 12, note.c_str(), -1, SQLITE_TRANSIENT);
    checkStepDone(db, stmt, sqlite3_step(stmt));
}

std::vector<EvaluationRecord> EvalRepo::listLatestCombined(int limit) {
    sqlite3* db = db_.rawHandle();
    // Deduplicate to the latest combined evaluation per ticker, sorted highest score first.
    const char* sql =
        "SELECT id, ticker, eval_time, algo_id, score, confidence, verdict, "
        "       consensus_pct, gkyz_vol, ou_half_life, amihud_shock, perm_entropy, note "
        "FROM evaluations "
        "WHERE algo_id = 'combined' AND id IN ("
        "    SELECT MAX(id) FROM evaluations WHERE algo_id = 'combined' GROUP BY ticker"
        ") "
        "ORDER BY score DESC LIMIT ?;";
    sqlite3_stmt* stmt = nullptr;
    checkPrepare(db, sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr));
    sqlite3_bind_int(stmt, 1, limit);

    std::vector<EvaluationRecord> out;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        EvaluationRecord r;
        r.id = sqlite3_column_int64(stmt, 0);
        r.ticker = colText(stmt, 1);
        r.evalTime = sqlite3_column_int64(stmt, 2);
        r.algoId = colText(stmt, 3);
        r.score = sqlite3_column_double(stmt, 4);
        r.confidence = sqlite3_column_double(stmt, 5);
        r.verdict = colText(stmt, 6);
        r.consensusPct = sqlite3_column_double(stmt, 7);
        r.gkyzVol = sqlite3_column_double(stmt, 8);
        r.ouHalfLife = sqlite3_column_double(stmt, 9);
        r.amihudShock = sqlite3_column_double(stmt, 10);
        r.permEntropy = sqlite3_column_double(stmt, 11);
        r.note = colText(stmt, 12);
        out.push_back(std::move(r));
    }
    sqlite3_finalize(stmt);
    return out;
}

std::vector<AlgoScoreSummary> EvalRepo::listLatestAlgoScores(const std::string& ticker) {
    sqlite3* db = db_.rawHandle();
    const char* sql =
        "SELECT algo_id, score, confidence, verdict, note "
        "FROM evaluations "
        "WHERE ticker = ? AND algo_id != 'combined' AND id IN ("
        "    SELECT MAX(id) FROM evaluations WHERE ticker = ? AND algo_id != 'combined' GROUP BY algo_id"
        ") "
        "ORDER BY ABS(score) DESC, algo_id ASC;";
    sqlite3_stmt* stmt = nullptr;
    checkPrepare(db, sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr));
    sqlite3_bind_text(stmt, 1, ticker.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, ticker.c_str(), -1, SQLITE_TRANSIENT);

    std::vector<AlgoScoreSummary> out;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        AlgoScoreSummary s;
        s.algoId = colText(stmt, 0);
        s.score = sqlite3_column_double(stmt, 1);
        s.confidence = sqlite3_column_double(stmt, 2);
        s.verdict = colText(stmt, 3);
        s.note = colText(stmt, 4);
        out.push_back(std::move(s));
    }
    sqlite3_finalize(stmt);
    return out;
}

LedgerState LedgerRepo::getState() {
    sqlite3* db = db_.rawHandle();
    const char* sql =
        "SELECT active_mode, cash_available, equity_total, last_broker_sync_at, last_sync_drift "
        "FROM ledger_state WHERE id = 1;";
    sqlite3_stmt* stmt = nullptr;
    checkPrepare(db, sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr));
    LedgerState s;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        s.activeMode = colText(stmt, 0);
        s.cashAvailable = sqlite3_column_double(stmt, 1);
        s.equityTotal = sqlite3_column_double(stmt, 2);
        s.lastBrokerSyncAt = sqlite3_column_int64(stmt, 3);
        s.lastSyncDrift = sqlite3_column_double(stmt, 4);
    }
    sqlite3_finalize(stmt);
    return s;
}

void LedgerRepo::updateState(const LedgerState& state) {
    sqlite3* db = db_.rawHandle();
    const char* sql =
        "UPDATE ledger_state SET active_mode = ?, cash_available = ?, equity_total = ?, "
        "last_broker_sync_at = ?, last_sync_drift = ? WHERE id = 1;";
    sqlite3_stmt* stmt = nullptr;
    checkPrepare(db, sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr));
    sqlite3_bind_text(stmt, 1, state.activeMode.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_double(stmt, 2, state.cashAvailable);
    sqlite3_bind_double(stmt, 3, state.equityTotal);
    sqlite3_bind_int64(stmt, 4, state.lastBrokerSyncAt);
    sqlite3_bind_double(stmt, 5, state.lastSyncDrift);
    checkStepDone(db, stmt, sqlite3_step(stmt));
}

int64_t LedgerRepo::openPosition(const PositionRecord& p) {
    sqlite3* db = db_.rawHandle();
    const char* sql =
        "INSERT INTO positions (ticker, broker, qty, avg_entry, opened_at, stop_price, target_price, status) "
        "VALUES (?, ?, ?, ?, ?, ?, ?, 'open');";
    sqlite3_stmt* stmt = nullptr;
    checkPrepare(db, sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr));
    sqlite3_bind_text(stmt, 1, p.ticker.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, p.broker.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_double(stmt, 3, p.qty);
    sqlite3_bind_double(stmt, 4, p.avgEntry);
    sqlite3_bind_int64(stmt, 5, p.openedAt);
    sqlite3_bind_double(stmt, 6, p.stopPrice);
    sqlite3_bind_double(stmt, 7, p.targetPrice);
    checkStepDone(db, stmt, sqlite3_step(stmt));
    return sqlite3_last_insert_rowid(db);
}

void LedgerRepo::closePosition(int64_t positionId) {
    sqlite3* db = db_.rawHandle();
    const char* sql = "UPDATE positions SET status = 'closed', qty = 0 WHERE id = ?;";
    sqlite3_stmt* stmt = nullptr;
    checkPrepare(db, sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr));
    sqlite3_bind_int64(stmt, 1, positionId);
    checkStepDone(db, stmt, sqlite3_step(stmt));
}

void LedgerRepo::updatePositionQtyAndEntry(int64_t positionId, double qty, double avgEntry) {
    sqlite3* db = db_.rawHandle();
    const char* sql = "UPDATE positions SET qty = ?, avg_entry = ? WHERE id = ?;";
    sqlite3_stmt* stmt = nullptr;
    checkPrepare(db, sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr));
    sqlite3_bind_double(stmt, 1, qty);
    sqlite3_bind_double(stmt, 2, avgEntry);
    sqlite3_bind_int64(stmt, 3, positionId);
    checkStepDone(db, stmt, sqlite3_step(stmt));
}

std::vector<PositionRecord> LedgerRepo::listOpenPositions() {
    sqlite3* db = db_.rawHandle();
    const char* sql =
        "SELECT id, ticker, broker, qty, avg_entry, opened_at, stop_price, target_price, status "
        "FROM positions WHERE status = 'open' ORDER BY opened_at ASC;";
    sqlite3_stmt* stmt = nullptr;
    checkPrepare(db, sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr));
    std::vector<PositionRecord> out;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        PositionRecord p;
        p.id = sqlite3_column_int64(stmt, 0);
        p.ticker = colText(stmt, 1);
        p.broker = colText(stmt, 2);
        p.qty = sqlite3_column_double(stmt, 3);
        p.avgEntry = sqlite3_column_double(stmt, 4);
        p.openedAt = sqlite3_column_int64(stmt, 5);
        p.stopPrice = sqlite3_column_double(stmt, 6);
        p.targetPrice = sqlite3_column_double(stmt, 7);
        p.status = colText(stmt, 8);
        out.push_back(std::move(p));
    }
    sqlite3_finalize(stmt);
    return out;
}

void LedgerRepo::insertTrade(const FillRecord& f, int64_t positionId, const std::string& reason) {
    sqlite3* db = db_.rawHandle();
    const char* sql =
        "INSERT INTO trades (position_id, ticker, broker, is_paper, side, qty, price, fee_slippage, reason, executed_at) "
        "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?);";
    sqlite3_stmt* stmt = nullptr;
    checkPrepare(db, sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr));
    sqlite3_bind_int64(stmt, 1, positionId);
    sqlite3_bind_text(stmt, 2, f.ticker.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, f.broker.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt, 4, f.isPaper ? 1 : 0);
    sqlite3_bind_text(stmt, 5, f.side.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_double(stmt, 6, f.qty);
    sqlite3_bind_double(stmt, 7, f.price);
    sqlite3_bind_double(stmt, 8, f.fee);
    sqlite3_bind_text(stmt, 9, reason.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(stmt, 10, f.t);
    checkStepDone(db, stmt, sqlite3_step(stmt));
}

std::vector<FillRecord> LedgerRepo::listRecentTrades(int limit) {
    sqlite3* db = db_.rawHandle();
    const char* sql =
        "SELECT executed_at, ticker, side, broker, qty, price, fee_slippage, is_paper "
        "FROM trades ORDER BY executed_at DESC, id DESC LIMIT ?;";
    sqlite3_stmt* stmt = nullptr;
    checkPrepare(db, sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr));
    sqlite3_bind_int(stmt, 1, limit);
    std::vector<FillRecord> out;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        FillRecord f;
        f.t = sqlite3_column_int64(stmt, 0);
        f.ticker = colText(stmt, 1);
        f.side = colText(stmt, 2);
        f.broker = colText(stmt, 3);
        f.qty = sqlite3_column_double(stmt, 4);
        f.price = sqlite3_column_double(stmt, 5);
        f.fee = sqlite3_column_double(stmt, 6);
        f.isPaper = sqlite3_column_int(stmt, 7) != 0;
        out.push_back(std::move(f));
    }
    sqlite3_finalize(stmt);
    return out;
}

int LedgerRepo::countBuysSince(int64_t sinceUnix) {
    sqlite3* db = db_.rawHandle();
    const char* sql =
        "SELECT COUNT(*) FROM trades WHERE side = 'buy' AND executed_at >= ?;";
    sqlite3_stmt* stmt = nullptr;
    checkPrepare(db, sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr));
    sqlite3_bind_int64(stmt, 1, sinceUnix);
    int count = 0;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        count = sqlite3_column_int(stmt, 0);
    }
    sqlite3_finalize(stmt);
    return count;
}

void LedgerRepo::resetPaper(double startingCash) {
    db_.transaction([&]() {
        db_.exec("DELETE FROM trades WHERE is_paper = 1 OR broker = 'paper';");
        db_.exec("DELETE FROM positions WHERE broker = 'paper';");
        LedgerState state = getState();
        state.activeMode = "paper";
        state.cashAvailable = startingCash;
        state.equityTotal = startingCash;
        state.lastSyncDrift = 0.0;
        updateState(state);
    });
}

int64_t LlmAuditRepo::insertRun(const LlmRunRecord& r) {
    sqlite3* db = db_.rawHandle();
    const char* sql =
        "INSERT INTO llm_runs (run_time, mode, providers, prompt_text, responses_json, decisions_json, cash_snapshot) "
        "VALUES (?, ?, ?, ?, ?, ?, ?);";
    sqlite3_stmt* stmt = nullptr;
    checkPrepare(db, sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr));
    sqlite3_bind_int64(stmt, 1, r.runTime);
    sqlite3_bind_text(stmt, 2, r.mode.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, r.providers.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 4, r.promptText.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 5, r.responsesJson.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 6, r.decisionsJson.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_double(stmt, 7, r.cashSnapshot);
    checkStepDone(db, stmt, sqlite3_step(stmt));
    return sqlite3_last_insert_rowid(db);
}

std::vector<LlmRunRecord> LlmAuditRepo::listRecent(int limit) {
    sqlite3* db = db_.rawHandle();
    const char* sql =
        "SELECT id, run_time, mode, providers, prompt_text, responses_json, decisions_json, cash_snapshot "
        "FROM llm_runs ORDER BY id DESC LIMIT ?;";
    sqlite3_stmt* stmt = nullptr;
    checkPrepare(db, sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr));
    sqlite3_bind_int(stmt, 1, limit);
    std::vector<LlmRunRecord> out;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        LlmRunRecord r;
        r.id = sqlite3_column_int64(stmt, 0);
        r.runTime = sqlite3_column_int64(stmt, 1);
        r.mode = colText(stmt, 2);
        r.providers = colText(stmt, 3);
        r.promptText = colText(stmt, 4);
        r.responsesJson = colText(stmt, 5);
        r.decisionsJson = colText(stmt, 6);
        r.cashSnapshot = sqlite3_column_double(stmt, 7);
        out.push_back(std::move(r));
    }
    sqlite3_finalize(stmt);
    return out;
}

int64_t JobRepo::startJob(const std::string& jobName,
                          int pid,
                          int64_t startedAt,
                          const std::string& summary) {
    sqlite3* db = db_.rawHandle();
    const char* sql =
        "INSERT INTO jobs (job_name, pid, started_at, status, summary) "
        "VALUES (?, ?, ?, 'running', ?);";
    sqlite3_stmt* stmt = nullptr;
    checkPrepare(db, sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr));
    sqlite3_bind_text(stmt, 1, jobName.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt, 2, pid);
    sqlite3_bind_int64(stmt, 3, startedAt);
    sqlite3_bind_text(stmt, 4, summary.c_str(), -1, SQLITE_TRANSIENT);
    checkStepDone(db, stmt, sqlite3_step(stmt));
    return sqlite3_last_insert_rowid(db);
}

void JobRepo::finishJob(int64_t id,
                        int64_t finishedAt,
                        int exitCode,
                        const std::string& status,
                        const std::string& summary) {
    sqlite3* db = db_.rawHandle();
    const char* sql =
        "UPDATE jobs SET finished_at = ?, exit_code = ?, status = ?, summary = ? WHERE id = ?;";
    sqlite3_stmt* stmt = nullptr;
    checkPrepare(db, sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr));
    sqlite3_bind_int64(stmt, 1, finishedAt);
    sqlite3_bind_int(stmt, 2, exitCode);
    sqlite3_bind_text(stmt, 3, status.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 4, summary.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(stmt, 5, id);
    checkStepDone(db, stmt, sqlite3_step(stmt));
}

std::vector<JobRecord> JobRepo::listRecent(int limit) {
    sqlite3* db = db_.rawHandle();
    const char* sql =
        "SELECT id, job_name, pid, started_at, COALESCE(finished_at, 0), "
        "       COALESCE(exit_code, 0), status, COALESCE(summary, '') "
        "FROM jobs ORDER BY id DESC LIMIT ?;";
    sqlite3_stmt* stmt = nullptr;
    checkPrepare(db, sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr));
    sqlite3_bind_int(stmt, 1, limit);
    std::vector<JobRecord> out;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        JobRecord j;
        j.id = sqlite3_column_int64(stmt, 0);
        j.jobName = colText(stmt, 1);
        j.pid = sqlite3_column_int(stmt, 2);
        j.startedAt = sqlite3_column_int64(stmt, 3);
        j.finishedAt = sqlite3_column_int64(stmt, 4);
        j.exitCode = sqlite3_column_int(stmt, 5);
        j.status = colText(stmt, 6);
        j.summary = colText(stmt, 7);
        out.push_back(std::move(j));
    }
    sqlite3_finalize(stmt);
    return out;
}

}  // namespace quantariat
