#pragma once

#include "core/Types.hpp"
#include "data/MarketData.hpp"
#include "data/OptionsSource.hpp"
#include "storage/SqliteDatabase.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace quantariat {

struct PositionRecord {
    int64_t id = 0;
    std::string ticker;
    std::string broker;
    double qty = 0.0;
    double avgEntry = 0.0;
    int64_t openedAt = 0;
    double stopPrice = 0.0;
    double targetPrice = 0.0;
    std::string status = "open";
};

struct JobRecord {
    int64_t id = 0;
    std::string jobName;
    int pid = 0;
    int64_t startedAt = 0;
    int64_t finishedAt = 0;
    int exitCode = 0;
    std::string status;  // "running" | "ok" | "error" | "killed"
    std::string summary;
};

struct EvaluationRecord {
    int64_t id = 0;
    std::string ticker;
    int64_t evalTime = 0;
    std::string algoId;
    double score = 0.0;
    double confidence = 0.0;
    std::string verdict;
    double consensusPct = 0.0;
    double gkyzVol = 0.0;
    double ouHalfLife = 0.0;
    double amihudShock = 0.0;
    double permEntropy = 0.0;
    std::string note;
};

class UniverseRepo {
public:
    explicit UniverseRepo(SqliteDatabase& db) : db_(db) {}
    void upsert(const UniverseEntry& entry);
    void setActive(const std::string& ticker, bool active);
    void deactivateAll();
    std::vector<UniverseEntry> listByTier(TickerTier tier, int limit = 500);
    std::vector<UniverseEntry> listAllActive();

private:
    SqliteDatabase& db_;
};

class BarRepo {
public:
    explicit BarRepo(SqliteDatabase& db) : db_(db) {}
    void upsertBatch(const std::string& ticker,
                     const std::string& timeframe,
                     const std::vector<Candle>& candles);
    std::vector<Candle> getRecent(const std::string& ticker,
                                  const std::string& timeframe,
                                  int limit = 250);
    std::vector<Candle> getRange(const std::string& ticker,
                                 const std::string& timeframe,
                                 int64_t fromUnix,
                                 int64_t toUnix);

private:
    SqliteDatabase& db_;
};

class NewsRepo {
public:
    explicit NewsRepo(SqliteDatabase& db) : db_(db) {}
    void insertIgnore(const Headline& h);
    std::vector<Headline> listRecent(const std::string& ticker, int limit = 20);
    std::vector<Headline> listRecentStocks(int limit = 100);
    std::vector<Headline> listAllRecent(int limit = 100);

private:
    SqliteDatabase& db_;
};

class OptionsRepo {
public:
    explicit OptionsRepo(SqliteDatabase& db) : db_(db) {}
    void insert(const OptionsSnapshot& snap);
    std::optional<OptionsSnapshot> latestForTicker(const std::string& ticker);
    std::vector<OptionsSnapshot> listLatest(int limit = 50);

private:
    SqliteDatabase& db_;
};

struct AlgoScoreSummary {
    std::string algoId;
    double score = 0.0;
    double confidence = 0.0;
    std::string verdict;
    std::string note;
};

class EvalRepo {
public:
    explicit EvalRepo(SqliteDatabase& db) : db_(db) {}
    void insert(const std::string& ticker,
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
                const std::string& note);
    std::vector<EvaluationRecord> listLatestCombined(int limit = 30);
    std::vector<AlgoScoreSummary> listLatestAlgoScores(const std::string& ticker);

private:
    SqliteDatabase& db_;
};

class LedgerRepo {
public:
    explicit LedgerRepo(SqliteDatabase& db) : db_(db) {}
    LedgerState getState();
    void updateState(const LedgerState& state);
    int64_t openPosition(const PositionRecord& pos);
    void closePosition(int64_t positionId);
    void updatePositionQtyAndEntry(int64_t positionId, double qty, double avgEntry);
    std::vector<PositionRecord> listOpenPositions();
    void insertTrade(const FillRecord& fill, int64_t positionId, const std::string& reason);
    std::vector<FillRecord> listRecentTrades(int limit = 50);
    int countBuysSince(int64_t sinceUnix);
    void resetPaper(double startingCash);

private:
    SqliteDatabase& db_;
};

struct LlmRunRecord {
    int64_t id = 0;
    int64_t runTime = 0;
    std::string mode;
    std::string providers;
    std::string promptText;
    std::string responsesJson;
    std::string decisionsJson;
    double cashSnapshot = 0.0;
};

class LlmAuditRepo {
public:
    explicit LlmAuditRepo(SqliteDatabase& db) : db_(db) {}
    int64_t insertRun(const LlmRunRecord& rec);
    std::vector<LlmRunRecord> listRecent(int limit = 20);

private:
    SqliteDatabase& db_;
};

class JobRepo {
public:
    explicit JobRepo(SqliteDatabase& db) : db_(db) {}
    int64_t startJob(const std::string& jobName,
                     int pid,
                     int64_t startedAt,
                     const std::string& summary = "");
    void finishJob(int64_t id,
                   int64_t finishedAt,
                   int exitCode,
                   const std::string& status,
                   const std::string& summary);
    std::vector<JobRecord> listRecent(int limit = 50);

private:
    SqliteDatabase& db_;
};

}  // namespace quantariat
