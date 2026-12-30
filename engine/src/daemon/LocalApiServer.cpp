#include "daemon/LocalApiServer.hpp"

#include "algos/AlgoRegistry.hpp"
#include "algos/RRuntimeCheck.hpp"
#include "core/Json.hpp"
#include "core/Clock.hpp"
#include "core/MarketHours.hpp"
#include "daemon/Scheduler.hpp"
#include "data/NewsSources.hpp"
#include "data/OptionsSource.hpp"
#include "data/UniverseManager.hpp"
#include "llm/CliLlmClient.hpp"
#include "llm/LmStudioClient.hpp"
#include "storage/Repositories.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cerrno>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <poll.h>
#include <sstream>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>

namespace quantariat {
namespace {

bool isAllowedSecretKey(const std::string& key) {
    return key == "GEMINI_API_KEY" ||
           key == "ANTHROPIC_API_KEY";
}

std::vector<std::string> tailFileLines(const std::string& path, size_t maxLines) {
    std::ifstream in(path);
    std::vector<std::string> lines;
    std::string line;
    while (std::getline(in, line)) {
        lines.push_back(std::move(line));
    }
    if (lines.size() > maxLines) {
        lines.erase(lines.begin(), lines.begin() + static_cast<ptrdiff_t>(lines.size() - maxLines));
    }
    return lines;
}

}  // namespace

LocalApiServer::LocalApiServer(Config& cfg,
                               SqliteDatabase& db,
                               SecretsStore& secrets,
                               Logger& logger,
                               std::atomic<bool>& paused,
                               RunJobFn runJob,
                               KillJobFn killJob,
                               JobLogFn jobLog)
    : cfg_(cfg),
      db_(db),
      secrets_(secrets),
      logger_(logger),
      paused_(paused),
      runJob_(std::move(runJob)),
      killJob_(std::move(killJob)),
      jobLog_(std::move(jobLog)) {}

std::string LocalApiServer::defaultSocketPath(const Config& cfg) {
    return (std::filesystem::path(cfg.resolvedDataDir()) / "quantariat.sock").string();
}

ApiResponse LocalApiServer::handleRequest(const std::string& method,
                                          const std::string& path,
                                          const std::string& body) {
    // Handle /news/test without holding the DB mutex since it performs an external curl fetch.
    if (method == "POST" && path == "/news/test") {
        try {
            JsonValue req = JsonValue::parse(body);
            std::string url = req.at("url").asString();
            auto res = RssNewsSource::testFeed(url);
            JsonValue::Array samples;
            for (const auto& t : res.sampleTitles) samples.emplace_back(t);
            JsonValue out;
            out["ok"] = res.ok;
            out["item_count"] = res.itemCount;
            out["sample_titles"] = std::move(samples);
            out["error"] = res.error;
            return {res.ok ? 200 : 400, out.dump(false)};
        } catch (const std::exception& ex) {
            return {400, std::string("{\"ok\":false,\"error\":\"") +
                             JsonValue::escapeString(ex.what()) + "\"}"};
        }
    }

    auto dbLock = db_.lock();
    if (method == "GET" && path == "/status") {
        auto sum = db_.summary();
        static RCheckResult cachedRCheck = RRuntimeCheck::check(cfg_.rscriptPath);
        JsonValue out;
        out["running"] = true;
        out["paused"] = paused_.load();
        out["broker_mode"] = sum.ledger.activeMode;
        out["cash_available"] = sum.ledger.cashAvailable;
        out["equity_total"] = sum.ledger.equityTotal;
        out["universe_count"] = sum.universeCount;
        out["bar_count"] = sum.barCount;
        out["evaluation_count"] = sum.evaluationCount;
        out["open_positions"] = sum.openPositionCount;
        out["trades_count"] = sum.tradeCount;
        out["rscript_ok"] = cachedRCheck.ok;
        out["rscript_version"] = cachedRCheck.version;
        out["max_pct_per_stock"] = cfg_.maxPctPerStock;
        out["min_order_dollars"] = cfg_.minOrderDollars;
        out["min_hold_hours"] = cfg_.minHoldHours;
        out["max_hold_hours"] = cfg_.maxHoldHours;
        out["min_gkyz_vol"] = cfg_.minGkyzVol;
        out["max_open_positions"] = cfg_.maxOpenPositions;
        out["max_new_buys_per_day"] = cfg_.maxNewBuysPerDay;
        out["buy_enter_threshold"] = cfg_.buyEnterThreshold;
        out["llm_mode"] = cfg_.llmMode;
        out["primary_provider"] = cfg_.primaryProvider;
        out["reduced_llm_off_hours"] = cfg_.reducedLlmOffHours;
        out["block_closed_market_trades"] = cfg_.blockClosedMarketTrades;
        {
            const int64_t nowTs = nowUnixSeconds();
            out["eastern_time"] = MarketHours::formatEasternTime(nowTs);
            JsonValue::Array mhArr;
            for (const auto& ms : MarketHours::allExchangeStatuses(nowTs)) {
                JsonValue mObj;
                mObj["exchange"] = ms.exchange;
                mObj["session"] = ms.sessionLabel;
                mObj["is_open"] = ms.isOpen;
                mObj["is_regular"] = ms.isRegular;
                mObj["detail"] = ms.detail;
                mhArr.push_back(std::move(mObj));
            }
            out["market_hours"] = std::move(mhArr);
        }
        return {200, out.dump(false)};
    }

    if (method == "GET" && path == "/jobs") {
        JobRepo repo(db_);
        JsonValue::Array arr;
        const std::filesystem::path jobsLogDir = std::filesystem::path(cfg_.logsDir()) / "jobs";
        for (const auto& j : repo.listRecent(50)) {
            const auto logFile = jobsLogDir / (j.jobName + "_" + std::to_string(j.startedAt) + ".log");
            JsonValue obj;
            obj["id"] = j.id;
            obj["job_name"] = j.jobName;
            obj["pid"] = j.pid;
            obj["started_at"] = j.startedAt;
            obj["finished_at"] = j.finishedAt;
            obj["exit_code"] = j.exitCode;
            obj["status"] = j.status;
            obj["summary"] = j.summary;
            obj["has_log"] = std::filesystem::exists(logFile);
            arr.push_back(std::move(obj));
        }
        return {200, JsonValue(std::move(arr)).dump(false)};
    }

    if (method == "POST" && path == "/jobs/clear") {
        db_.exec("DELETE FROM jobs WHERE status != 'running';");
        logger_.info("jobs", "Cleared finished/killed/error job history");
        return {200, "{\"ok\":true}"};
    }

    if (method == "POST" && path.rfind("/jobs/", 0) == 0 &&
        path.size() > 10 && path.substr(path.size() - 4) == "/run") {
        std::string jobId = path.substr(6, path.size() - 10);
        bool ok = runJob_ ? runJob_(jobId) : false;
        JsonValue out;
        out["ok"] = ok;
        out["job_id"] = jobId;
        return {ok ? 200 : 400, out.dump(false)};
    }

    if (method == "POST" && path.rfind("/jobs/", 0) == 0 &&
        path.size() > 11 && path.substr(path.size() - 5) == "/kill") {
        std::string pidStr = path.substr(6, path.size() - 11);
        int pid = 0;
        try { pid = std::stoi(pidStr); } catch (...) { pid = 0; }
        bool ok = (pid > 0 && killJob_) ? killJob_(pid) : false;
        JsonValue out;
        out["ok"] = ok;
        out["pid"] = pid;
        return {ok ? 200 : 400, out.dump(false)};
    }

    if (method == "GET" && path.rfind("/jobs/", 0) == 0 &&
        path.size() > 10 && path.substr(path.size() - 4) == "/log") {
        std::string pidStr = path.substr(6, path.size() - 10);
        int pid = 0;
        try { pid = std::stoi(pidStr); } catch (...) { pid = 0; }
        std::string logText = (pid > 0 && jobLog_) ? jobLog_(pid) : "";
        JsonValue out;
        out["pid"] = pid;
        out["output"] = logText;
        return {200, out.dump(false)};
    }

    if (method == "GET" && path == "/algos") {
        JsonValue::Array arr;
        for (const auto& a : AlgoRegistry::scanFolder(cfg_.algosDir)) {
            JsonValue obj;
            obj["id"] = a.id;
            obj["name"] = a.name;
            obj["path"] = a.path;
            obj["horizon"] = a.horizon;
            obj["weight"] = a.weight;
            obj["enabled"] = a.enabled;
            arr.push_back(std::move(obj));
        }
        return {200, JsonValue(std::move(arr)).dump(false)};
    }

    if (method == "POST" && path.rfind("/algos/", 0) == 0 && path.size() > 7) {
        std::string algoId = path.substr(7);
        if (algoId.find('/') != std::string::npos || algoId.find("..") != std::string::npos) {
            return {400, "{\"ok\":false,\"error\":\"Invalid algo id\"}"};
        }
        try {
            JsonValue req = JsonValue::parse(body);
            auto fullPath = std::filesystem::path(cfg_.algosDir) / algoId;
            if (!std::filesystem::exists(fullPath)) {
                return {404, "{\"ok\":false,\"error\":\"Algo not found\"}"};
            }
            AlgoMeta cur = AlgoRegistry::parseMetadata(fullPath.string());
            bool enabled = req.contains("enabled") ? req.at("enabled").asBool(cur.enabled) : cur.enabled;
            double weight = req.contains("weight") ? req.at("weight").asDouble(cur.weight) : cur.weight;
            weight = std::clamp(weight, 0.0, 10.0);
            bool ok = AlgoRegistry::updateMetadata(fullPath.string(), enabled, weight);
            logger_.info("algos", "Updated " + algoId + " enabled=" + (enabled ? "true" : "false") +
                                  " weight=" + std::to_string(weight));
            JsonValue out;
            out["ok"] = ok;
            out["id"] = algoId;
            out["enabled"] = enabled;
            out["weight"] = weight;
            return {ok ? 200 : 500, out.dump(false)};
        } catch (const std::exception& ex) {
            return {400, std::string("{\"ok\":false,\"error\":\"") +
                             JsonValue::escapeString(ex.what()) + "\"}"};
        }
    }

    if (method == "GET" && path == "/universe") {
        UniverseRepo repo(db_);
        JsonValue::Array arr;
        for (const auto& e : repo.listAllActive()) {
            JsonValue obj;
            obj["ticker"] = e.ticker;
            obj["exchange"] = e.exchange;
            obj["tier"] = toString(e.tier);
            obj["avg_dollar_vol"] = e.avgDollarVol;
            obj["active"] = e.active;
            obj["last_polled_at"] = e.lastPolledAt;
            arr.push_back(std::move(obj));
        }
        return {200, JsonValue(std::move(arr)).dump(false)};
    }

    if (method == "POST" && path == "/universe") {
        try {
            JsonValue req = JsonValue::parse(body);
            std::string rawTickers = req.at("tickers").asString();
            std::string tierStr = req.contains("tier") ? req.at("tier").asString() : "hot";
            TickerTier tier = tierStr == "warm" ? TickerTier::Warm :
                              tierStr == "cold" ? TickerTier::Cold : TickerTier::Hot;
            std::string defaultExchange = req.contains("exchange") ? req.at("exchange").asString() : "NASDAQ";

            UniverseRepo repo(db_);
            JsonValue::Array added;
            std::stringstream ss(rawTickers);
            std::string token;
            while (std::getline(ss, token, ',')) {
                std::string t;
                for (char ch : token) {
                    if (!std::isspace(static_cast<unsigned char>(ch))) {
                        t.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(ch))));
                    }
                }
                if (t.empty()) continue;
                bool isTsx = t.size() > 3 && t.substr(t.size() - 3) == ".TO";
                std::string ex = isTsx ? "TSX" : defaultExchange;
                repo.upsert({t, ex, tier, 10000000.0, true, 0});
                added.emplace_back(t);
            }
            if (added.empty()) {
                return {400, "{\"ok\":false,\"error\":\"No valid tickers provided\"}"};
            }
            logger_.info("universe", "Added " + std::to_string(added.size()) + " ticker(s) tier=" + tierStr);
            UniverseManager::saveSourceMode(cfg_, "custom");
            JsonValue out;
            out["ok"] = true;
            out["added"] = std::move(added);
            return {200, out.dump(false)};
        } catch (const std::exception& ex) {
            return {400, std::string("{\"ok\":false,\"error\":\"") +
                             JsonValue::escapeString(ex.what()) + "\"}"};
        }
    }

    if (method == "DELETE" && path.rfind("/universe/", 0) == 0 && path.size() > 10) {
        std::string ticker = path.substr(10);
        std::transform(ticker.begin(), ticker.end(), ticker.begin(),
                       [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
        UniverseRepo repo(db_);
        repo.setActive(ticker, false);
        UniverseManager::saveSourceMode(cfg_, "custom");
        logger_.info("universe", "Deactivated ticker=" + ticker);
        JsonValue out;
        out["ok"] = true;
        out["ticker"] = ticker;
        return {200, out.dump(false)};
    }

    if (method == "POST" && path == "/universe/refresh") {
        UniverseRepo repo(db_);
        std::string csvHint;
        if (!cfg_.loadedFrom.empty() && cfg_.loadedFrom[0] != '<') {
            csvHint = (std::filesystem::path(cfg_.loadedFrom).parent_path().parent_path() / "default_tickers.csv").string();
        }
        auto seed = UniverseManager::seedBaselineUniverse(cfg_.includeTsx, csvHint);
        for (const auto& entry : seed) {
            repo.upsert(entry);
        }
        logger_.info("universe", "Refreshed baseline universe count=" + std::to_string(seed.size()));
        JsonValue out;
        out["ok"] = true;
        out["count"] = static_cast<int64_t>(seed.size());
        return {200, out.dump(false)};
    }

    if (method == "POST" && path == "/universe/preset") {
        try {
            JsonValue req = JsonValue::parse(body);
            std::string preset = req.contains("preset") ? req.at("preset").asString() : "limited";
            if (preset != "limited" && preset != "full") {
                return {400, "{\"ok\":false,\"error\":\"preset must be 'limited' or 'full'\"}"};
            }
            std::string csvPath = UniverseManager::resolvePresetCsvPath(cfg_, preset);
            std::vector<UniverseEntry> entries;
            if (!csvPath.empty()) {
                entries = UniverseManager::loadFromCsvFile(csvPath, cfg_.includeTsx);
            }
            if (entries.empty()) {
                entries = UniverseManager::seedBaselineUniverse(cfg_.includeTsx);
            }

            UniverseRepo repo(db_);
            db_.transaction([&]() {
                repo.deactivateAll();
                for (const auto& entry : entries) {
                    repo.upsert(entry);
                }
            });
            UniverseManager::saveSourceMode(cfg_, preset);
            logger_.info("universe", "Applied preset '" + preset + "' count=" + std::to_string(entries.size()));
            JsonValue out;
            out["ok"] = true;
            out["preset"] = preset;
            out["count"] = static_cast<int64_t>(entries.size());
            return {200, out.dump(false)};
        } catch (const std::exception& ex) {
            return {400, std::string("{\"ok\":false,\"error\":\"") +
                             JsonValue::escapeString(ex.what()) + "\"}"};
        }
    }

    if (method == "POST" && path == "/universe/import") {
        try {
            JsonValue req = JsonValue::parse(body);
            std::string csvText = req.at("csv").asString();
            std::string mode = req.contains("mode") ? req.at("mode").asString() : "merge";
            if (mode != "merge" && mode != "overwrite") {
                return {400, "{\"ok\":false,\"error\":\"mode must be 'merge' or 'overwrite'\"}"};
            }
            auto entries = UniverseManager::parseCsv(csvText, cfg_.includeTsx);
            if (entries.empty()) {
                return {400, "{\"ok\":false,\"error\":\"No valid tickers found in CSV\"}"};
            }
            UniverseRepo repo(db_);
            db_.transaction([&]() {
                if (mode == "overwrite") {
                    repo.deactivateAll();
                }
                for (const auto& entry : entries) {
                    repo.upsert(entry);
                }
            });
            UniverseManager::saveSourceMode(cfg_, "custom");
            logger_.info("universe", "Imported " + std::to_string(entries.size()) + " ticker(s) mode=" + mode);
            JsonValue out;
            out["ok"] = true;
            out["mode"] = mode;
            out["count"] = static_cast<int64_t>(entries.size());
            return {200, out.dump(false)};
        } catch (const std::exception& ex) {
            return {400, std::string("{\"ok\":false,\"error\":\"") +
                             JsonValue::escapeString(ex.what()) + "\"}"};
        }
    }

    if (method == "POST" && path == "/ledger/paper/adjust") {
        LedgerRepo repo(db_);
        auto state = repo.getState();
        if (state.activeMode != "paper") {
            return {400, "{\"ok\":false,\"error\":\"Paper cash adjustments are only allowed in paper mode\"}"};
        }
        try {
            JsonValue req = JsonValue::parse(body);
            double delta = req.at("delta").asDouble(0.0);
            if (state.cashAvailable + delta < 0.0) {
                return {400, "{\"ok\":false,\"error\":\"Insufficient paper cash for withdrawal\"}"};
            }
            state.cashAvailable += delta;
            state.equityTotal = std::max(0.0, state.equityTotal + delta);
            repo.updateState(state);
            logger_.info("paper-ledger", "Adjusted paper cash delta=" + std::to_string(delta) +
                                         " new_cash=" + std::to_string(state.cashAvailable));
            JsonValue out;
            out["ok"] = true;
            out["cash_available"] = state.cashAvailable;
            out["equity_total"] = state.equityTotal;
            return {200, out.dump(false)};
        } catch (const std::exception& ex) {
            return {400, std::string("{\"ok\":false,\"error\":\"") +
                             JsonValue::escapeString(ex.what()) + "\"}"};
        }
    }

    if (method == "POST" && path == "/ledger/paper/reset") {
        LedgerRepo repo(db_);
        auto state = repo.getState();
        if (state.activeMode != "paper") {
            return {400, "{\"ok\":false,\"error\":\"Paper reset is only allowed in paper mode\"}"};
        }
        try {
            JsonValue req = JsonValue::parse(body);
            double startingCash = req.contains("starting_cash")
                                      ? req.at("starting_cash").asDouble(cfg_.startingCash)
                                      : cfg_.startingCash;
            if (startingCash <= 0.0) {
                return {400, "{\"ok\":false,\"error\":\"starting_cash must be positive\"}"};
            }
            repo.resetPaper(startingCash);
            logger_.info("paper-ledger", "Reset paper account to $" + std::to_string(startingCash));
            JsonValue out;
            out["ok"] = true;
            out["cash_available"] = startingCash;
            out["equity_total"] = startingCash;
            return {200, out.dump(false)};
        } catch (const std::exception& ex) {
            return {400, std::string("{\"ok\":false,\"error\":\"") +
                             JsonValue::escapeString(ex.what()) + "\"}"};
        }
    }

    if (method == "GET" && path == "/shortlist") {
        EvalRepo repo(db_);
        JsonValue::Array arr;
        for (const auto& e : repo.listLatestCombined(30)) {
            JsonValue obj;
            obj["ticker"] = e.ticker;
            obj["eval_time"] = e.evalTime;
            obj["score"] = e.score;
            obj["confidence"] = e.confidence;
            obj["verdict"] = e.verdict;
            obj["consensus_pct"] = e.consensusPct;
            obj["gkyz_vol"] = e.gkyzVol;
            obj["ou_half_life"] = e.ouHalfLife;
            obj["amihud_shock"] = e.amihudShock;
            obj["perm_entropy"] = e.permEntropy;
            obj["note"] = e.note;
            arr.push_back(std::move(obj));
        }
        return {200, JsonValue(std::move(arr)).dump(false)};
    }

    if (method == "GET" && path == "/ledger") {
        LedgerRepo repo(db_);
        auto s = repo.getState();
        JsonValue::Array posArr;
        for (const auto& p : repo.listOpenPositions()) {
            JsonValue obj;
            obj["id"] = p.id;
            obj["ticker"] = p.ticker;
            obj["broker"] = p.broker;
            obj["qty"] = p.qty;
            obj["avg_entry"] = p.avgEntry;
            obj["opened_at"] = p.openedAt;
            obj["stop_price"] = p.stopPrice;
            obj["target_price"] = p.targetPrice;
            posArr.push_back(std::move(obj));
        }
        JsonValue::Array tradeArr;
        for (const auto& t : repo.listRecentTrades(50)) {
            JsonValue obj;
            obj["t"] = t.t;
            obj["ticker"] = t.ticker;
            obj["side"] = t.side;
            obj["broker"] = t.broker;
            obj["qty"] = t.qty;
            obj["price"] = t.price;
            obj["fee"] = t.fee;
            obj["is_paper"] = t.isPaper;
            tradeArr.push_back(std::move(obj));
        }
        JsonValue out;
        out["active_mode"] = s.activeMode;
        out["cash_available"] = s.cashAvailable;
        out["equity_total"] = s.equityTotal;
        out["last_broker_sync_at"] = s.lastBrokerSyncAt;
        out["last_sync_drift"] = s.lastSyncDrift;
        out["positions"] = std::move(posArr);
        out["trades"] = std::move(tradeArr);
        return {200, out.dump(false)};
    }

    if (method == "GET" && path == "/config") {
        JsonValue out;
        out["algos_dir"] = cfg_.algosDir;
        out["rscript_path"] = cfg_.rscriptPath;
        out["max_pct_per_stock"] = cfg_.maxPctPerStock;
        out["min_order_dollars"] = cfg_.minOrderDollars;
        out["min_hold_hours"] = cfg_.minHoldHours;
        out["max_hold_hours"] = cfg_.maxHoldHours;
        out["min_gkyz_vol"] = cfg_.minGkyzVol;
        out["max_open_positions"] = cfg_.maxOpenPositions;
        out["max_new_buys_per_day"] = cfg_.maxNewBuysPerDay;
        out["buy_enter_threshold"] = cfg_.buyEnterThreshold;
        out["paper_slippage_bps"] = cfg_.paperSlippageBps;
        out["include_tsx"] = cfg_.includeTsx;
        out["block_closed_market_trades"] = cfg_.blockClosedMarketTrades;
        out["llm_mode"] = cfg_.llmMode;
        out["primary_provider"] = cfg_.primaryProvider;
        out["trader_model"] = cfg_.traderModel;
        out["reduced_llm_off_hours"] = cfg_.reducedLlmOffHours;
        out["agy_enabled"] = cfg_.agyEnabled;
        out["agy_path"] = cfg_.agyPath;
        out["agy_found"] = CliLlmClient::binaryExists(cfg_.agyPath);
        out["agy_resolved_path"] = CliLlmClient::resolveBinaryPath(cfg_.agyPath);
        {
            JsonValue::Array mArr;
            for (const auto& m : cfg_.agyModels) mArr.emplace_back(m);
            out["agy_models"] = std::move(mArr);
        }
        out["claude_enabled"] = cfg_.claudeEnabled;
        out["claude_path"] = cfg_.claudePath;
        out["claude_found"] = CliLlmClient::binaryExists(cfg_.claudePath);
        out["claude_resolved_path"] = CliLlmClient::resolveBinaryPath(cfg_.claudePath);
        {
            JsonValue::Array cArr;
            for (const auto& m : cfg_.claudeModels) cArr.emplace_back(m);
            out["claude_models"] = std::move(cArr);
        }
        out["lmstudio_enabled"] = cfg_.lmstudioEnabled;
        out["lmstudio_endpoint"] = cfg_.lmstudioEndpoint;
        {
            JsonValue::Array lArr;
            for (const auto& m : cfg_.lmstudioModels) lArr.emplace_back(m);
            out["lmstudio_models"] = std::move(lArr);
        }
        out["active_broker_mode"] = cfg_.activeBrokerMode;
        out["universe_source"] = UniverseManager::readSourceMode(cfg_);
        out["publish_enabled"] = cfg_.publishEnabled;
        out["git_repo_path"] = cfg_.gitRepoPath;
        out["publish_subfolder"] = cfg_.publishSubfolder;
        return {200, out.dump(false)};
    }

    if (method == "GET" && path == "/config/schedule") {
        JsonValue out;
        out["active_window_enabled"] = cfg_.activeWindowEnabled;
        out["active_window_start_et"] = cfg_.activeWindowStartEt;
        out["active_window_end_et"] = cfg_.activeWindowEndEt;
        out["active_window_weekdays_only"] = cfg_.activeWindowWeekdaysOnly;
        out["in_active_window"] = !cfg_.activeWindowEnabled ||
                                  Scheduler::isWithinActiveWindow(
                                      nowUnixSeconds(), cfg_.activeWindowStartEt,
                                      cfg_.activeWindowEndEt, cfg_.activeWindowWeekdaysOnly);
        out["tier1_enabled"] = cfg_.tier1Enabled;
        out["tier1_interval_sec"] = cfg_.tier1IntervalSec;
        out["tier2_enabled"] = cfg_.tier2Enabled;
        out["tier2_interval_sec"] = cfg_.tier2IntervalSec;
        out["tier3_am_enabled"] = cfg_.tier3AmEnabled;
        out["tier3_am_et"] = cfg_.tier3AmEt;
        out["tier3_mid_enabled"] = cfg_.tier3MidEnabled;
        out["tier3_mid_et"] = cfg_.tier3MidEt;
        out["tier3_enabled"] = cfg_.tier3Enabled;
        out["tier3_daily_et"] = cfg_.tier3DailyEt;
        out["news_schedule_enabled"] = cfg_.newsScheduleEnabled;
        out["news_interval_sec"] = cfg_.newsIntervalSec;
        out["options_enabled"] = cfg_.optionsEnabled;
        out["options_interval_sec"] = cfg_.optionsIntervalSec;
        out["llm_schedule_enabled"] = cfg_.llmScheduleEnabled;
        out["llm_interval_sec"] = cfg_.llmIntervalSec;
        out["publish_enabled"] = cfg_.publishEnabled;
        out["publish_interval_sec"] = cfg_.publishIntervalSec;
        return {200, out.dump(false)};
    }

    if (method == "POST" && path == "/config/schedule") {
        try {
            JsonValue req = JsonValue::parse(body);
            auto validHhmm = [](const std::string& s) {
                return s.size() >= 4 && s.size() <= 5 && s.find(':') != std::string::npos;
            };
            if (req.contains("active_window_enabled")) cfg_.activeWindowEnabled = req.at("active_window_enabled").asBool(cfg_.activeWindowEnabled);
            if (req.contains("active_window_start_et") && req.at("active_window_start_et").isString()) {
                std::string v = req.at("active_window_start_et").asString();
                if (validHhmm(v)) cfg_.activeWindowStartEt = v;
            }
            if (req.contains("active_window_end_et") && req.at("active_window_end_et").isString()) {
                std::string v = req.at("active_window_end_et").asString();
                if (validHhmm(v)) cfg_.activeWindowEndEt = v;
            }
            if (req.contains("active_window_weekdays_only")) {
                cfg_.activeWindowWeekdaysOnly = req.at("active_window_weekdays_only").asBool(cfg_.activeWindowWeekdaysOnly);
            }
            if (req.contains("tier1_enabled")) cfg_.tier1Enabled = req.at("tier1_enabled").asBool(cfg_.tier1Enabled);
            if (req.contains("tier1_interval_sec")) cfg_.tier1IntervalSec = std::clamp(req.at("tier1_interval_sec").asInt(cfg_.tier1IntervalSec), 60, 86400);
            if (req.contains("tier2_enabled")) cfg_.tier2Enabled = req.at("tier2_enabled").asBool(cfg_.tier2Enabled);
            if (req.contains("tier2_interval_sec")) cfg_.tier2IntervalSec = std::clamp(req.at("tier2_interval_sec").asInt(cfg_.tier2IntervalSec), 300, 86400);
            if (req.contains("tier3_am_enabled")) cfg_.tier3AmEnabled = req.at("tier3_am_enabled").asBool(cfg_.tier3AmEnabled);
            if (req.contains("tier3_am_et") && req.at("tier3_am_et").isString()) {
                std::string v = req.at("tier3_am_et").asString();
                if (validHhmm(v)) cfg_.tier3AmEt = v;
            }
            if (req.contains("tier3_mid_enabled")) cfg_.tier3MidEnabled = req.at("tier3_mid_enabled").asBool(cfg_.tier3MidEnabled);
            if (req.contains("tier3_mid_et") && req.at("tier3_mid_et").isString()) {
                std::string v = req.at("tier3_mid_et").asString();
                if (validHhmm(v)) cfg_.tier3MidEt = v;
            }
            if (req.contains("tier3_enabled")) cfg_.tier3Enabled = req.at("tier3_enabled").asBool(cfg_.tier3Enabled);
            if (req.contains("tier3_daily_et") && req.at("tier3_daily_et").isString()) {
                std::string et = req.at("tier3_daily_et").asString();
                if (validHhmm(et)) cfg_.tier3DailyEt = et;
            }
            if (req.contains("news_schedule_enabled")) cfg_.newsScheduleEnabled = req.at("news_schedule_enabled").asBool(cfg_.newsScheduleEnabled);
            if (req.contains("news_interval_sec")) cfg_.newsIntervalSec = std::clamp(req.at("news_interval_sec").asInt(cfg_.newsIntervalSec), 300, 86400);
            if (req.contains("options_enabled")) cfg_.optionsEnabled = req.at("options_enabled").asBool(cfg_.optionsEnabled);
            if (req.contains("options_interval_sec")) cfg_.optionsIntervalSec = std::clamp(req.at("options_interval_sec").asInt(cfg_.optionsIntervalSec), 300, 86400);
            if (req.contains("llm_schedule_enabled")) cfg_.llmScheduleEnabled = req.at("llm_schedule_enabled").asBool(cfg_.llmScheduleEnabled);
            if (req.contains("llm_interval_sec")) cfg_.llmIntervalSec = std::clamp(req.at("llm_interval_sec").asInt(cfg_.llmIntervalSec), 300, 86400);
            if (req.contains("publish_enabled")) cfg_.publishEnabled = req.at("publish_enabled").asBool(cfg_.publishEnabled);
            if (req.contains("publish_interval_sec")) cfg_.publishIntervalSec = std::clamp(req.at("publish_interval_sec").asInt(cfg_.publishIntervalSec), 60, 86400);

            auto overridePath = std::filesystem::path(cfg_.resolvedDataDir()) / "schedule_config.json";
            std::error_code ec;
            std::filesystem::create_directories(overridePath.parent_path(), ec);
            JsonValue saved;
            saved["active_window_enabled"] = cfg_.activeWindowEnabled;
            saved["active_window_start_et"] = cfg_.activeWindowStartEt;
            saved["active_window_end_et"] = cfg_.activeWindowEndEt;
            saved["active_window_weekdays_only"] = cfg_.activeWindowWeekdaysOnly;
            saved["tier1_enabled"] = cfg_.tier1Enabled;
            saved["tier1_interval_sec"] = cfg_.tier1IntervalSec;
            saved["tier2_enabled"] = cfg_.tier2Enabled;
            saved["tier2_interval_sec"] = cfg_.tier2IntervalSec;
            saved["tier3_am_enabled"] = cfg_.tier3AmEnabled;
            saved["tier3_am_et"] = cfg_.tier3AmEt;
            saved["tier3_mid_enabled"] = cfg_.tier3MidEnabled;
            saved["tier3_mid_et"] = cfg_.tier3MidEt;
            saved["tier3_enabled"] = cfg_.tier3Enabled;
            saved["tier3_daily_et"] = cfg_.tier3DailyEt;
            saved["news_schedule_enabled"] = cfg_.newsScheduleEnabled;
            saved["news_interval_sec"] = cfg_.newsIntervalSec;
            saved["options_enabled"] = cfg_.optionsEnabled;
            saved["options_interval_sec"] = cfg_.optionsIntervalSec;
            saved["llm_schedule_enabled"] = cfg_.llmScheduleEnabled;
            saved["llm_interval_sec"] = cfg_.llmIntervalSec;
            saved["publish_enabled"] = cfg_.publishEnabled;
            saved["publish_interval_sec"] = cfg_.publishIntervalSec;
            std::ofstream outFile(overridePath, std::ios::trunc);
            if (outFile.is_open()) {
                outFile << saved.dump(true) << "\n";
            }

            logger_.info("schedule-config", "Updated schedule (window=" + cfg_.activeWindowStartEt + "-" +
                                            cfg_.activeWindowEndEt + " ET, tier3_am=" + cfg_.tier3AmEt +
                                            ", tier3_mid=" + cfg_.tier3MidEt + ")");
            saved["in_active_window"] = !cfg_.activeWindowEnabled ||
                                        Scheduler::isWithinActiveWindow(
                                            nowUnixSeconds(), cfg_.activeWindowStartEt,
                                            cfg_.activeWindowEndEt, cfg_.activeWindowWeekdaysOnly);
            saved["ok"] = true;
            return {200, saved.dump(false)};
        } catch (const std::exception& ex) {
            return {400, std::string("{\"ok\":false,\"error\":\"") +
                             JsonValue::escapeString(ex.what()) + "\"}"};
        }
    }

    if (method == "GET" && path == "/options") {
        OptionsRepo repo(db_);
        JsonValue::Array arr;
        for (const auto& s : repo.listLatest(50)) {
            JsonValue obj;
            obj["ticker"] = s.ticker;
            obj["provider"] = s.provider;
            obj["snapshot_time"] = s.snapshotTime;
            obj["expiry_time"] = s.expiryTime;
            obj["underlying_price"] = s.underlyingPrice;
            obj["call_volume"] = s.callVolume;
            obj["put_volume"] = s.putVolume;
            obj["call_oi"] = s.callOpenInterest;
            obj["put_oi"] = s.putOpenInterest;
            obj["put_call_ratio"] = s.putCallRatio;
            obj["atm_iv"] = s.atmImpliedVol;
            arr.push_back(std::move(obj));
        }
        return {200, JsonValue(std::move(arr)).dump(false)};
    }

    if (method == "GET" && path == "/config/options") {
        JsonValue out;
        out["enabled"] = cfg_.optionsEnabled;
        out["provider"] = cfg_.optionsProvider;
        out["interval_sec"] = cfg_.optionsIntervalSec;
        out["max_tickers_per_run"] = cfg_.optionsMaxTickers;
        out["only_during_market_hours"] = cfg_.optionsOnlyMarketHours;
        return {200, out.dump(false)};
    }

    if (method == "POST" && path == "/config/options") {
        try {
            JsonValue req = JsonValue::parse(body);
            if (req.contains("enabled")) {
                cfg_.optionsEnabled = req.at("enabled").asBool(cfg_.optionsEnabled);
            }
            if (req.contains("provider") && req.at("provider").isString() &&
                !req.at("provider").asString().empty()) {
                cfg_.optionsProvider = req.at("provider").asString();
            }
            if (req.contains("interval_sec")) {
                cfg_.optionsIntervalSec = std::clamp(req.at("interval_sec").asInt(cfg_.optionsIntervalSec), 300, 86400);
            }
            if (req.contains("max_tickers_per_run")) {
                cfg_.optionsMaxTickers = std::clamp(req.at("max_tickers_per_run").asInt(cfg_.optionsMaxTickers), 1, 50);
            }
            if (req.contains("only_during_market_hours")) {
                cfg_.optionsOnlyMarketHours = req.at("only_during_market_hours").asBool(cfg_.optionsOnlyMarketHours);
            }

            auto overridePath = std::filesystem::path(cfg_.resolvedDataDir()) / "options_config.json";
            std::error_code ec;
            std::filesystem::create_directories(overridePath.parent_path(), ec);
            JsonValue saved;
            saved["enabled"] = cfg_.optionsEnabled;
            saved["provider"] = cfg_.optionsProvider;
            saved["interval_sec"] = cfg_.optionsIntervalSec;
            saved["max_tickers_per_run"] = cfg_.optionsMaxTickers;
            saved["only_during_market_hours"] = cfg_.optionsOnlyMarketHours;
            std::ofstream outFile(overridePath, std::ios::trunc);
            if (outFile.is_open()) {
                outFile << saved.dump(true) << "\n";
            }

            logger_.info("options-config", "Updated options config enabled=" +
                                           std::string(cfg_.optionsEnabled ? "true" : "false") +
                                           " provider=" + cfg_.optionsProvider);
            saved["ok"] = true;
            return {200, saved.dump(false)};
        } catch (const std::exception& ex) {
            return {400, std::string("{\"ok\":false,\"error\":\"") +
                             JsonValue::escapeString(ex.what()) + "\"}"};
        }
    }

    if (method == "GET" && path == "/config/news") {
        JsonValue::Array feeds;
        for (const auto& f : cfg_.rssFeeds) {
            JsonValue obj;
            obj["url"] = f.url;
            obj["tag"] = f.tag;
            feeds.push_back(std::move(obj));
        }
        JsonValue out;
        out["yahoo_news_enabled"] = cfg_.yahooNewsEnabled;
        out["rss_enabled"] = cfg_.rssEnabled;
        out["rss_feeds"] = std::move(feeds);
        out["include_general_macro"] = cfg_.includeGeneralMacro;
        out["lookback_hours"] = cfg_.newsLookbackHours;
        out["max_headlines_per_ticker"] = cfg_.maxHeadlinesPerTicker;
        out["max_market_headlines"] = cfg_.maxMarketHeadlines;
        out["news_char_budget"] = cfg_.newsCharBudget;
        return {200, out.dump(false)};
    }

    if (method == "POST" && path == "/config/news") {
        try {
            JsonValue req = JsonValue::parse(body);
            if (req.contains("yahoo_news_enabled")) {
                cfg_.yahooNewsEnabled = req.at("yahoo_news_enabled").asBool(cfg_.yahooNewsEnabled);
            }
            if (req.contains("rss_enabled")) {
                cfg_.rssEnabled = req.at("rss_enabled").asBool(cfg_.rssEnabled);
            }
            if (req.contains("rss_feeds") && req.at("rss_feeds").isArray()) {
                std::vector<RssFeedEntry> validated;
                for (const auto& item : req.at("rss_feeds").asArray()) {
                    std::string url;
                    std::string tag;
                    if (item.isString()) {
                        url = item.asString();
                    } else if (item.isObject() && item.contains("url")) {
                        url = item.at("url").asString();
                        if (item.contains("tag") && item.at("tag").isString()) {
                            tag = item.at("tag").asString();
                        }
                    } else {
                        continue;
                    }
                    if (url.empty()) continue;
                    if (url.rfind("http://", 0) != 0 && url.rfind("https://", 0) != 0) {
                        return {400, "{\"ok\":false,\"error\":\"RSS feed URLs must start with http:// or https://\"}"};
                    }
                    auto existing = std::find_if(validated.begin(), validated.end(),
                                                 [&](const RssFeedEntry& e) { return e.url == url; });
                    if (existing == validated.end()) {
                        validated.push_back({std::move(url), std::move(tag)});
                    } else if (!tag.empty()) {
                        existing->tag = std::move(tag);
                    }
                }
                cfg_.rssFeeds = std::move(validated);
            }
            if (req.contains("include_general_macro")) {
                cfg_.includeGeneralMacro = req.at("include_general_macro").asBool(cfg_.includeGeneralMacro);
            }
            if (req.contains("lookback_hours")) {
                cfg_.newsLookbackHours = std::clamp(req.at("lookback_hours").asInt(cfg_.newsLookbackHours), 1, 720);
            }
            if (req.contains("max_headlines_per_ticker")) {
                cfg_.maxHeadlinesPerTicker = std::clamp(req.at("max_headlines_per_ticker").asInt(cfg_.maxHeadlinesPerTicker), 1, 20);
            }
            if (req.contains("max_market_headlines")) {
                cfg_.maxMarketHeadlines = std::clamp(req.at("max_market_headlines").asInt(cfg_.maxMarketHeadlines), 0, 20);
            }
            if (req.contains("news_char_budget")) {
                cfg_.newsCharBudget = std::clamp(req.at("news_char_budget").asInt(cfg_.newsCharBudget), 500, 20000);
            }

            auto overridePath = std::filesystem::path(cfg_.resolvedDataDir()) / "news_config.json";
            std::error_code ec;
            std::filesystem::create_directories(overridePath.parent_path(), ec);
            JsonValue::Array savedFeeds;
            for (const auto& f : cfg_.rssFeeds) {
                JsonValue obj;
                obj["url"] = f.url;
                obj["tag"] = f.tag;
                savedFeeds.push_back(std::move(obj));
            }
            JsonValue saved;
            saved["yahoo_news_enabled"] = cfg_.yahooNewsEnabled;
            saved["rss_enabled"] = cfg_.rssEnabled;
            saved["rss_feeds"] = savedFeeds;
            saved["include_general_macro"] = cfg_.includeGeneralMacro;
            saved["lookback_hours"] = cfg_.newsLookbackHours;
            saved["max_headlines_per_ticker"] = cfg_.maxHeadlinesPerTicker;
            saved["max_market_headlines"] = cfg_.maxMarketHeadlines;
            saved["news_char_budget"] = cfg_.newsCharBudget;
            std::ofstream outFile(overridePath, std::ios::trunc);
            if (outFile.is_open()) {
                outFile << saved.dump(true) << "\n";
            }

            logger_.info("news-config", "Updated news sources (yahoo=" +
                                        std::string(cfg_.yahooNewsEnabled ? "true" : "false") +
                                        ", rss=" + std::string(cfg_.rssEnabled ? "true" : "false") +
                                        ", feeds=" + std::to_string(cfg_.rssFeeds.size()) + ")");
            saved["ok"] = true;
            return {200, saved.dump(false)};
        } catch (const std::exception& ex) {
            return {400, std::string("{\"ok\":false,\"error\":\"") +
                             JsonValue::escapeString(ex.what()) + "\"}"};
        }
    }

    if (method == "GET" && (path == "/news" || path.rfind("/news?", 0) == 0)) {
        std::string tickerFilter;
        size_t qpos = path.find('?');
        if (qpos != std::string::npos) {
            std::string qs = path.substr(qpos + 1);
            if (qs.rfind("ticker=", 0) == 0) {
                tickerFilter = qs.substr(7);
                std::transform(tickerFilter.begin(), tickerFilter.end(), tickerFilter.begin(),
                               [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
            }
        }
        NewsRepo repo(db_);
        std::vector<Headline> items;
        if (tickerFilter.empty()) {
            // Return both stock headlines and MARKET macro headlines separately
            // so high-volume RSS feeds never crowd out per-stock Yahoo news.
            auto stockItems = repo.listRecentStocks(100);
            auto macroItems = repo.listRecent("MARKET", 50);
            items.reserve(stockItems.size() + macroItems.size());
            items.insert(items.end(), stockItems.begin(), stockItems.end());
            items.insert(items.end(), macroItems.begin(), macroItems.end());
            std::sort(items.begin(), items.end(), [](const Headline& a, const Headline& b) {
                return a.publishedAt > b.publishedAt;
            });
        } else {
            items = repo.listRecent(tickerFilter, 100);
        }
        JsonValue::Array arr;
        for (const auto& h : items) {
            JsonValue obj;
            obj["ticker"] = h.ticker;
            obj["source"] = h.source;
            obj["title"] = h.title;
            obj["url"] = h.url;
            obj["published_at"] = h.publishedAt;
            obj["fetched_at"] = h.fetchedAt;
            arr.push_back(std::move(obj));
        }
        return {200, JsonValue(std::move(arr)).dump(false)};
    }

    if (method == "POST" && path == "/config/publish") {
        try {
            JsonValue req = JsonValue::parse(body);
            if (req.contains("publish_enabled")) {
                cfg_.publishEnabled = req.at("publish_enabled").asBool(cfg_.publishEnabled);
            }
            if (req.contains("git_repo_path")) {
                cfg_.gitRepoPath = req.at("git_repo_path").asString();
            }
            if (req.contains("publish_subfolder")) {
                cfg_.publishSubfolder = req.at("publish_subfolder").asString();
            }

            auto overridePath = std::filesystem::path(cfg_.resolvedDataDir()) / "publish_config.json";
            std::error_code ec;
            std::filesystem::create_directories(overridePath.parent_path(), ec);
            JsonValue saved;
            saved["publish_enabled"] = cfg_.publishEnabled;
            saved["git_repo_path"] = cfg_.gitRepoPath;
            saved["publish_subfolder"] = cfg_.publishSubfolder;
            std::ofstream outFile(overridePath, std::ios::trunc);
            if (outFile.is_open()) {
                outFile << saved.dump(true) << "\n";
            }

            logger_.info("publish-config", "Updated git publish target enabled=" +
                                           std::string(cfg_.publishEnabled ? "true" : "false") +
                                           " repo=" + cfg_.gitRepoPath);
            saved["ok"] = true;
            return {200, saved.dump(false)};
        } catch (const std::exception& ex) {
            return {400, std::string("{\"ok\":false,\"error\":\"") +
                             JsonValue::escapeString(ex.what()) + "\"}"};
        }
    }

    if (method == "POST" && path == "/config/risk") {
        try {
            JsonValue req = JsonValue::parse(body);
            if (req.contains("max_pct_per_stock")) {
                cfg_.maxPctPerStock = std::clamp(req.at("max_pct_per_stock").asDouble(cfg_.maxPctPerStock), 0.01, 1.0);
            }
            if (req.contains("min_order_dollars")) {
                cfg_.minOrderDollars = std::max(1.0, req.at("min_order_dollars").asDouble(cfg_.minOrderDollars));
            }
            if (req.contains("min_hold_hours")) {
                cfg_.minHoldHours = std::max(0, req.at("min_hold_hours").asInt(cfg_.minHoldHours));
            }
            if (req.contains("max_hold_hours")) {
                cfg_.maxHoldHours = std::max(1, req.at("max_hold_hours").asInt(cfg_.maxHoldHours));
            }
            if (req.contains("paper_slippage_bps")) {
                cfg_.paperSlippageBps = std::max(0.0, req.at("paper_slippage_bps").asDouble(cfg_.paperSlippageBps));
            }
            if (req.contains("include_tsx")) {
                cfg_.includeTsx = req.at("include_tsx").asBool(cfg_.includeTsx);
            }
            if (req.contains("min_gkyz_vol")) {
                cfg_.minGkyzVol = std::clamp(req.at("min_gkyz_vol").asDouble(cfg_.minGkyzVol), 0.0, 0.25);
            }
            if (req.contains("max_open_positions")) {
                cfg_.maxOpenPositions = std::clamp(req.at("max_open_positions").asInt(cfg_.maxOpenPositions), 0, 100);
            }
            if (req.contains("max_new_buys_per_day")) {
                cfg_.maxNewBuysPerDay = std::clamp(req.at("max_new_buys_per_day").asInt(cfg_.maxNewBuysPerDay), 0, 50);
            }
            if (req.contains("buy_enter_threshold")) {
                cfg_.buyEnterThreshold = std::clamp(req.at("buy_enter_threshold").asDouble(cfg_.buyEnterThreshold), 10.0, 90.0);
            }
            if (req.contains("block_closed_market_trades")) {
                cfg_.blockClosedMarketTrades =
                    req.at("block_closed_market_trades").asBool(cfg_.blockClosedMarketTrades);
            }

            auto overridePath = std::filesystem::path(cfg_.resolvedDataDir()) / "risk_config.json";
            std::error_code ec;
            std::filesystem::create_directories(overridePath.parent_path(), ec);
            JsonValue saved;
            saved["max_pct_per_stock"] = cfg_.maxPctPerStock;
            saved["min_order_dollars"] = cfg_.minOrderDollars;
            saved["min_hold_hours"] = cfg_.minHoldHours;
            saved["max_hold_hours"] = cfg_.maxHoldHours;
            saved["paper_slippage_bps"] = cfg_.paperSlippageBps;
            saved["include_tsx"] = cfg_.includeTsx;
            saved["min_gkyz_vol"] = cfg_.minGkyzVol;
            saved["max_open_positions"] = cfg_.maxOpenPositions;
            saved["max_new_buys_per_day"] = cfg_.maxNewBuysPerDay;
            saved["buy_enter_threshold"] = cfg_.buyEnterThreshold;
            saved["block_closed_market_trades"] = cfg_.blockClosedMarketTrades;
            std::ofstream outFile(overridePath, std::ios::trunc);
            if (outFile.is_open()) {
                outFile << saved.dump(true) << "\n";
            }

            logger_.info("risk-config", "Updated risk guardrails");
            saved["ok"] = true;
            return {200, saved.dump(false)};
        } catch (const std::exception& ex) {
            return {400, std::string("{\"ok\":false,\"error\":\"") +
                             JsonValue::escapeString(ex.what()) + "\"}"};
        }
    }

    auto serializeLmStudioDiscovery = [](const LmStudioDiscovery& disc, bool ok, const std::string& errOverride = "") {
        JsonValue::Array modelsArr;
        for (const auto& m : disc.models) {
            JsonValue obj;
            obj["id"] = m.id;
            obj["display_name"] = m.displayName;
            obj["loaded"] = m.loaded;
            obj["quantization"] = m.quantization;
            modelsArr.push_back(std::move(obj));
        }
        JsonValue out;
        out["ok"] = ok;
        out["endpoint"] = disc.endpoint;
        out["server_reachable"] = disc.serverReachable;
        out["source"] = disc.source;
        out["models"] = std::move(modelsArr);
        out["error"] = errOverride.empty() ? disc.error : errOverride;
        return out.dump(false);
    };

    if (method == "GET" && (path == "/llm/lmstudio/models" || path.rfind("/llm/lmstudio/models?", 0) == 0)) {
        std::string endpoint = cfg_.lmstudioEndpoint;
        size_t qpos = path.find('?');
        if (qpos != std::string::npos) {
            std::string qs = path.substr(qpos + 1);
            if (qs.rfind("endpoint=", 0) == 0) {
                std::string raw = qs.substr(9);
                std::string decoded;
                decoded.reserve(raw.size());
                for (size_t i = 0; i < raw.size(); ++i) {
                    if (raw[i] == '%' && i + 2 < raw.size()) {
                        auto hexVal = [](char c) -> int {
                            if (c >= '0' && c <= '9') return c - '0';
                            if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
                            if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
                            return -1;
                        };
                        int hi = hexVal(raw[i + 1]);
                        int lo = hexVal(raw[i + 2]);
                        if (hi >= 0 && lo >= 0) {
                            decoded.push_back(static_cast<char>((hi << 4) | lo));
                            i += 2;
                            continue;
                        }
                    } else if (raw[i] == '+') {
                        decoded.push_back(' ');
                        continue;
                    }
                    decoded.push_back(raw[i]);
                }
                if (!decoded.empty()) endpoint = decoded;
            }
        }
        auto disc = LmStudioClient::discoverModels(endpoint);
        return {200, serializeLmStudioDiscovery(disc, true)};
    }

    if (method == "POST" && path == "/llm/lmstudio/server/start") {
        std::string endpoint = cfg_.lmstudioEndpoint;
        if (!body.empty()) {
            try {
                JsonValue req = JsonValue::parse(body);
                if (req.isObject() && req.contains("endpoint") && req.at("endpoint").isString() &&
                    !req.at("endpoint").asString().empty()) {
                    endpoint = req.at("endpoint").asString();
                }
            } catch (...) {
            }
        }
        auto [started, msg] = LmStudioClient::startLocalServer(endpoint);
        logger_.info("lmstudio", std::string("Start local server (") + endpoint + "): " +
                                 (started ? "ok" : msg));
        auto disc = LmStudioClient::discoverModels(endpoint);
        return {started || disc.serverReachable ? 200 : 500,
                serializeLmStudioDiscovery(disc, started || disc.serverReachable,
                                           started ? "" : msg)};
    }

    if (method == "POST" && path == "/llm/lmstudio/server/stop") {
        std::string endpoint = cfg_.lmstudioEndpoint;
        if (!body.empty()) {
            try {
                JsonValue req = JsonValue::parse(body);
                if (req.isObject() && req.contains("endpoint") && req.at("endpoint").isString() &&
                    !req.at("endpoint").asString().empty()) {
                    endpoint = req.at("endpoint").asString();
                }
            } catch (...) {
            }
        }
        auto [stopped, msg] = LmStudioClient::stopLocalServer();
        logger_.info("lmstudio", std::string("Stop local server: ") + (stopped ? "ok" : msg));
        auto disc = LmStudioClient::discoverModels(endpoint);
        return {200, serializeLmStudioDiscovery(disc, stopped, stopped ? "" : msg)};
    }

    if (method == "POST" && path == "/config/llm") {
        try {
            JsonValue req = JsonValue::parse(body);
            if (req.contains("agy_enabled")) cfg_.agyEnabled = req.at("agy_enabled").asBool(cfg_.agyEnabled);
            if (req.contains("agy_path")) cfg_.agyPath = req.at("agy_path").asString();
            if (req.contains("agy_models") && req.at("agy_models").isArray()) {
                cfg_.agyModels.clear();
                for (const auto& m : req.at("agy_models").asArray()) {
                    if (m.isString() && !m.asString().empty()) {
                        cfg_.agyModels.push_back(m.asString());
                    }
                }
            }
            if (req.contains("claude_enabled")) cfg_.claudeEnabled = req.at("claude_enabled").asBool(cfg_.claudeEnabled);
            if (req.contains("claude_path")) cfg_.claudePath = req.at("claude_path").asString();
            if (req.contains("claude_models") && req.at("claude_models").isArray()) {
                cfg_.claudeModels.clear();
                for (const auto& m : req.at("claude_models").asArray()) {
                    if (m.isString() && !m.asString().empty()) {
                        cfg_.claudeModels.push_back(m.asString());
                    }
                }
            }
            if (req.contains("lmstudio_enabled")) {
                cfg_.lmstudioEnabled = req.at("lmstudio_enabled").asBool(cfg_.lmstudioEnabled);
            }
            if (req.contains("lmstudio_endpoint") && req.at("lmstudio_endpoint").isString()) {
                cfg_.lmstudioEndpoint = LmStudioClient::normalizeEndpoint(req.at("lmstudio_endpoint").asString());
            }
            if (req.contains("lmstudio_models") && req.at("lmstudio_models").isArray()) {
                cfg_.lmstudioModels.clear();
                for (const auto& m : req.at("lmstudio_models").asArray()) {
                    if (m.isString() && !m.asString().empty()) {
                        cfg_.lmstudioModels.push_back(m.asString());
                    }
                }
            }
            if (req.contains("llm_mode")) cfg_.llmMode = req.at("llm_mode").asString();
            if (req.contains("primary_provider")) cfg_.primaryProvider = req.at("primary_provider").asString();
            if (req.contains("trader_model")) cfg_.traderModel = req.at("trader_model").asString();
            if (req.contains("reduced_llm_off_hours")) {
                cfg_.reducedLlmOffHours =
                    req.at("reduced_llm_off_hours").asBool(cfg_.reducedLlmOffHours);
            }

            // Multiple providers are now allowed simultaneously and merged into a single model pool.
            cfg_.enabledProviders.clear();
            if (cfg_.agyEnabled) cfg_.enabledProviders.push_back("agy");
            if (cfg_.claudeEnabled) cfg_.enabledProviders.push_back("claude");
            if (cfg_.lmstudioEnabled) cfg_.enabledProviders.push_back("lmstudio");

            if (cfg_.traderModel.rfind("agy:", 0) == 0 && cfg_.agyEnabled) {
                cfg_.primaryProvider = "agy";
            } else if (cfg_.traderModel.rfind("claude:", 0) == 0 && cfg_.claudeEnabled) {
                cfg_.primaryProvider = "claude";
            } else if (cfg_.traderModel.rfind("lmstudio:", 0) == 0 && cfg_.lmstudioEnabled) {
                cfg_.primaryProvider = "lmstudio";
            } else if (!cfg_.enabledProviders.empty()) {
                cfg_.primaryProvider = cfg_.enabledProviders.front();
            }

            // Persist local override file under data_dir so restarts preserve UI settings
            auto overridePath = std::filesystem::path(cfg_.resolvedDataDir()) / "llm_config.json";
            std::error_code ec;
            std::filesystem::create_directories(overridePath.parent_path(), ec);
            JsonValue::Array savedModels;
            for (const auto& m : cfg_.agyModels) savedModels.emplace_back(m);
            JsonValue::Array savedClaudeModels;
            for (const auto& m : cfg_.claudeModels) savedClaudeModels.emplace_back(m);
            JsonValue::Array savedLmStudioModels;
            for (const auto& m : cfg_.lmstudioModels) savedLmStudioModels.emplace_back(m);
            JsonValue saved;
            saved["agy_enabled"] = cfg_.agyEnabled;
            saved["agy_path"] = cfg_.agyPath;
            saved["agy_models"] = savedModels;
            saved["claude_enabled"] = cfg_.claudeEnabled;
            saved["claude_path"] = cfg_.claudePath;
            saved["claude_models"] = savedClaudeModels;
            saved["lmstudio_enabled"] = cfg_.lmstudioEnabled;
            saved["lmstudio_endpoint"] = cfg_.lmstudioEndpoint;
            saved["lmstudio_models"] = savedLmStudioModels;
            saved["llm_mode"] = cfg_.llmMode;
            saved["primary_provider"] = cfg_.primaryProvider;
            saved["trader_model"] = cfg_.traderModel;
            saved["reduced_llm_off_hours"] = cfg_.reducedLlmOffHours;
            std::ofstream outFile(overridePath, std::ios::trunc);
            if (outFile.is_open()) {
                outFile << saved.dump(true) << "\n";
            }

            logger_.info("llm-config", "Updated LLM settings (providers=" +
                                       std::to_string(cfg_.enabledProviders.size()) +
                                       ", agy=" + std::to_string(cfg_.agyEnabled ? cfg_.agyModels.size() : 0) +
                                       ", claude=" + std::to_string(cfg_.claudeEnabled ? cfg_.claudeModels.size() : 0) +
                                       ", lmstudio=" + std::to_string(cfg_.lmstudioEnabled ? cfg_.lmstudioModels.size() : 0) + ")");

            JsonValue out;
            out["ok"] = true;
            out["agy_enabled"] = cfg_.agyEnabled;
            out["agy_path"] = cfg_.agyPath;
            out["agy_found"] = CliLlmClient::binaryExists(cfg_.agyPath);
            out["agy_resolved_path"] = CliLlmClient::resolveBinaryPath(cfg_.agyPath);
            out["agy_models"] = std::move(savedModels);
            out["claude_enabled"] = cfg_.claudeEnabled;
            out["claude_path"] = cfg_.claudePath;
            out["claude_found"] = CliLlmClient::binaryExists(cfg_.claudePath);
            out["claude_resolved_path"] = CliLlmClient::resolveBinaryPath(cfg_.claudePath);
            out["claude_models"] = std::move(savedClaudeModels);
            out["lmstudio_enabled"] = cfg_.lmstudioEnabled;
            out["lmstudio_endpoint"] = cfg_.lmstudioEndpoint;
            out["lmstudio_models"] = std::move(savedLmStudioModels);
            out["llm_mode"] = cfg_.llmMode;
            out["primary_provider"] = cfg_.primaryProvider;
            out["trader_model"] = cfg_.traderModel;
            out["reduced_llm_off_hours"] = cfg_.reducedLlmOffHours;
            return {200, out.dump(false)};
        } catch (const std::exception& ex) {
            return {400, std::string("{\"ok\":false,\"error\":\"") +
                             JsonValue::escapeString(ex.what()) + "\"}"};
        }
    }

    if (method == "GET" && path == "/secrets/status") {
        // Strictly returns set/missing — NEVER secret values.
        JsonValue out;
        out["backend"] = secrets_.backendName();
        JsonValue keys;
        keys["GEMINI_API_KEY"] = secrets_.hasSecret("GEMINI_API_KEY") ? "set" : "missing";
        keys["ANTHROPIC_API_KEY"] = secrets_.hasSecret("ANTHROPIC_API_KEY") ? "set" : "missing";
        out["keys"] = std::move(keys);
        return {200, out.dump(false)};
    }

    if (method == "POST" && path == "/secrets") {
        try {
            JsonValue req = JsonValue::parse(body);
            const std::string& key = req.at("key").asString();
            const std::string& val = req.at("value").asString();
            if (!isAllowedSecretKey(key) || val.empty()) {
                return {400, "{\"ok\":false,\"error\":\"Invalid secret key or empty value\"}"};
            }
            bool saved = secrets_.setSecret(key, val);
            logger_.info("secrets", "Updated secret status for key=" + key);
            JsonValue out;
            out["ok"] = saved;
            out["key"] = key;
            out["status"] = saved ? "set" : "error";
            return {saved ? 200 : 500, out.dump(false)};
        } catch (const std::exception& ex) {
            return {400, std::string("{\"ok\":false,\"error\":\"") +
                             JsonValue::escapeString(ex.what()) + "\"}"};
        }
    }

    if (method == "GET" && path == "/logs") {
        JsonValue::Array arr;
        for (const auto& line : tailFileLines(logger_.logFilePath(), 200)) {
            arr.emplace_back(line);
        }
        return {200, JsonValue(std::move(arr)).dump(false)};
    }

    if (method == "POST" && path == "/logs/clear") {
        std::ofstream out(logger_.logFilePath(), std::ios::trunc);
        out.close();
        return {200, "{\"ok\":true}"};
    }

    if (method == "POST" && path == "/daemon/pause") {
        paused_.store(true);
        logger_.info("daemon", "Daemon paused via local API");
        return {200, "{\"ok\":true,\"paused\":true}"};
    }

    if (method == "POST" && path == "/daemon/resume") {
        paused_.store(false);
        logger_.info("daemon", "Daemon resumed via local API");
        return {200, "{\"ok\":true,\"paused\":false}"};
    }

    return {404, "{\"error\":\"not found\"}"};
}

void LocalApiServer::serveUnixSocket(const std::string& socketPath, std::atomic<bool>& stopFlag) {
    std::filesystem::path sp(socketPath);
    if (sp.has_parent_path()) {
        std::error_code ec;
        std::filesystem::create_directories(sp.parent_path(), ec);
    }
    ::unlink(socketPath.c_str());

    int serverFd = ::socket(AF_UNIX, SOCK_STREAM, 0);
    if (serverFd < 0) {
        logger_.error("api", "Failed to create Unix socket: " + std::string(std::strerror(errno)));
        return;
    }

    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    if (socketPath.size() >= sizeof(addr.sun_path)) {
        logger_.error("api", "Socket path too long: " + socketPath);
        ::close(serverFd);
        return;
    }
    std::strncpy(addr.sun_path, socketPath.c_str(), sizeof(addr.sun_path) - 1);

    if (::bind(serverFd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0) {
        logger_.error("api", "Failed to bind Unix socket: " + std::string(std::strerror(errno)));
        ::close(serverFd);
        return;
    }
    ::chmod(socketPath.c_str(), S_IRUSR | S_IWUSR);
    if (::listen(serverFd, 64) < 0) {
        logger_.error("api", "Failed to listen on Unix socket");
        ::close(serverFd);
        return;
    }

    logger_.info("api", "LocalApiServer listening on " + socketPath);

    while (!stopFlag.load()) {
        pollfd pfd{serverFd, POLLIN, 0};
        int pr = ::poll(&pfd, 1, 250);
        if (pr <= 0) continue;

        int clientFd = ::accept(serverFd, nullptr, nullptr);
        if (clientFd < 0) continue;

#if defined(SO_NOSIGPIPE)
        int noSigPipe = 1;
        ::setsockopt(clientFd, SOL_SOCKET, SO_NOSIGPIPE, &noSigPipe, sizeof(noSigPipe));
#endif
        timeval tv{};
        tv.tv_sec = 5;
        tv.tv_usec = 0;
        ::setsockopt(clientFd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        ::setsockopt(clientFd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

        std::array<char, 8192> buf{};
        ssize_t n = ::read(clientFd, buf.data(), buf.size() - 1);
        if (n > 0) {
            std::string raw(buf.data(), static_cast<size_t>(n));
            std::istringstream iss(raw);
            std::string method, path;
            iss >> method >> path;

            std::string body;
            size_t headerEnd = raw.find("\r\n\r\n");
            if (headerEnd != std::string::npos) {
                body = raw.substr(headerEnd + 4);
            }

            ApiResponse resp;
            try {
                resp = handleRequest(method, path, body);
            } catch (const std::exception& ex) {
                logger_.error("api", "Unhandled exception in " + method + " " + path + ": " + ex.what());
                resp = {500, std::string("{\"ok\":false,\"error\":\"") +
                                 JsonValue::escapeString(ex.what()) + "\"}"};
            } catch (...) {
                logger_.error("api", "Unknown exception in " + method + " " + path);
                resp = {500, "{\"ok\":false,\"error\":\"Internal daemon error\"}"};
            }

            std::string statusText = resp.statusCode == 200 ? "OK" :
                                     resp.statusCode == 400 ? "Bad Request" :
                                     resp.statusCode == 404 ? "Not Found" : "Error";
            std::ostringstream http;
            http << "HTTP/1.1 " << resp.statusCode << " " << statusText << "\r\n"
                 << "Content-Type: application/json\r\n"
                 << "Content-Length: " << resp.jsonBody.size() << "\r\n"
                 << "Connection: close\r\n\r\n"
                 << resp.jsonBody;
            const std::string reply = http.str();
            size_t written = 0;
            while (written < reply.size()) {
                ssize_t w = ::write(clientFd, reply.data() + written, reply.size() - written);
                if (w < 0) {
                    if (errno == EINTR) continue;
                    break;
                }
                if (w == 0) break;
                written += static_cast<size_t>(w);
            }
        }
        ::close(clientFd);
    }

    ::close(serverFd);
    ::unlink(socketPath.c_str());
}

}  // namespace quantariat
