#include "algos/AlgoRegistry.hpp"
#include "algos/AlgoRunner.hpp"
#include "algos/RRuntimeCheck.hpp"
#include "backtest/BacktestDriver.hpp"
#include "backtest/BacktestEngine.hpp"
#include "backtest/BacktestMetrics.hpp"
#include "backtest/BacktestReportWriter.hpp"
#include "backtest/ValidationReport.hpp"
#include "broker/BrokerReconciler.hpp"
#include "broker/PaperBroker.hpp"
#include "broker/PaperTradeExecutor.hpp"
#include "core/Clock.hpp"
#include "core/Config.hpp"
#include "core/Logger.hpp"
#include "core/MarketHours.hpp"
#include "core/SecretsStore.hpp"
#include "daemon/LocalApiServer.hpp"
#include "daemon/ProcessRunner.hpp"
#include "daemon/Scheduler.hpp"
#include "data/NewsSources.hpp"
#include "data/OptionsSource.hpp"
#include "data/UniverseManager.hpp"
#include "data/YahooSource.hpp"
#include "llm/CliLlmClient.hpp"
#include "llm/LmStudioClient.hpp"
#include "llm/LlmGate.hpp"
#include "publish/GitSitePublisher.hpp"
#include "signal/RiskGuardrails.hpp"
#include "signal/SignalCombiner.hpp"
#include "storage/Repositories.hpp"
#include "storage/SqliteDatabase.hpp"

#include <algorithm>
#include <atomic>
#include <csignal>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

constexpr const char* kVersion = "0.3.0-phase3";
std::atomic<bool> gStopDaemon{false};

void handleSignal(int) {
    gStopDaemon.store(true);
}

void printUsage() {
    std::cout << "Quantariat Engine (" << kVersion << ")\n\n"
              << "Usage: quantariat <command> [options]\n\n"
              << "Commands:\n"
              << "  status        Verify Rscript, initialize SQLite DB, and print status\n"
              << "  scan          Run tiered market scan & R algos (--tier=1|2|3)\n"
              << "  daemon        Run supervisor loop & LocalApiServer on Unix socket\n"
              << "  llm-gate      Run batched LLM decision gate (Phase 5)\n"
              << "  sync-broker   Reconcile ledger with active broker (Phase 7)\n"
              << "  publish       Build & push hourly static JSON snapshot (Phase 6)\n"
              << "  backtest      Run historical point-in-time backtest (or --paper-summary)\n\n"
              << "Global options:\n"
              << "  --config <path>   Path to TOML config file (default: configs/default.toml)\n"
              << "  --data-dir <path> Override runtime data directory\n"
              << "  --rscript <path>  Override Rscript executable path\n"
              << "  --tier <1|2|3>    Scan tier (default: 1)\n"
              << "  --json            Output JSON (supported by 'status')\n"
              << "  -h, --help        Show this help message\n";
}

struct CliArgs {
    std::string command;
    std::string configPath;
    std::string dataDirOverride;
    std::string rscriptOverride;
    int tier = 1;
    bool json = false;
    bool help = false;
    std::vector<std::string> extras;
};

CliArgs parseArgs(int argc, char* argv[]) {
    CliArgs args;
    for (int i = 1; i < argc; ++i) {
        std::string tok = argv[i];
        if (tok == "-h" || tok == "--help") {
            args.help = true;
        } else if (tok == "--json") {
            args.json = true;
        } else if (tok == "--config" && i + 1 < argc) {
            args.configPath = argv[++i];
        } else if (tok == "--data-dir" && i + 1 < argc) {
            args.dataDirOverride = argv[++i];
        } else if (tok == "--rscript" && i + 1 < argc) {
            args.rscriptOverride = argv[++i];
        } else if (tok == "--tier" && i + 1 < argc) {
            std::string tv = argv[++i];
            args.tier = (tv == "all" || tv == "ALL") ? 0 : std::stoi(tv);
        } else if (tok.rfind("--tier=", 0) == 0) {
            std::string tv = tok.substr(7);
            args.tier = (tv == "all" || tv == "ALL") ? 0 : std::stoi(tv);
        } else if (args.command.empty()) {
            args.command = tok;
        } else {
            args.extras.push_back(tok);
        }
    }
    return args;
}

std::string jsonEscape(const std::string& input) {
    std::string out;
    out.reserve(input.size());
    for (char c : input) {
        if (c == '"') out += "\\\"";
        else if (c == '\\') out += "\\\\";
        else if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else if (c == '\t') out += "\\t";
        else out += c;
    }
    return out;
}

quantariat::TickerTier tierFromInt(int tier) {
    if (tier == 1) return quantariat::TickerTier::Hot;
    if (tier == 2) return quantariat::TickerTier::Warm;
    return quantariat::TickerTier::Cold;
}

int runStatus(const quantariat::Config& cfg,
              quantariat::Logger& logger,
              bool asJson) {
    auto rCheck = quantariat::RRuntimeCheck::verifyOrDie(cfg.rscriptPath);
    logger.info("r-check", "Verified " + rCheck.version);

    quantariat::SqliteDatabase db(cfg.databasePath());
    db.initSchema(cfg.startingCash, cfg.activeBrokerMode);
    auto summary = db.summary();
    logger.info("storage", "SQLite schema ready at " + db.path());

    quantariat::SecretsStore secrets;
    const bool hasGemini = secrets.hasSecret("GEMINI_API_KEY");
    const bool hasClaude = secrets.hasSecret("ANTHROPIC_API_KEY");

    if (asJson) {
        std::cout << "{\n"
                  << "  \"version\": \"" << kVersion << "\",\n"
                  << "  \"config_path\": \"" << jsonEscape(cfg.loadedFrom) << "\",\n"
                  << "  \"data_dir\": \"" << jsonEscape(cfg.resolvedDataDir()) << "\",\n"
                  << "  \"database_path\": \"" << jsonEscape(db.path()) << "\",\n"
                  << "  \"log_file\": \"" << jsonEscape(logger.logFilePath()) << "\",\n"
                  << "  \"rscript\": {\"ok\": true, \"path\": \"" << jsonEscape(rCheck.path)
                  << "\", \"version\": \"" << jsonEscape(rCheck.version) << "\"},\n"
                  << "  \"broker_mode\": \"" << jsonEscape(summary.ledger.activeMode) << "\",\n"
                  << "  \"cash_available\": " << std::fixed << std::setprecision(2) << summary.ledger.cashAvailable << ",\n"
                  << "  \"equity_total\": " << std::fixed << std::setprecision(2) << summary.ledger.equityTotal << ",\n"
                  << "  \"secrets\": {\"gemini_api_key\": \"" << (hasGemini ? "set" : "missing")
                  << "\", \"anthropic_api_key\": \"" << (hasClaude ? "set" : "missing") << "\"},\n"
                  << "  \"counts\": {\n"
                  << "    \"universe\": " << summary.universeCount << ",\n"
                  << "    \"bars\": " << summary.barCount << ",\n"
                  << "    \"news\": " << summary.newsCount << ",\n"
                  << "    \"evaluations\": " << summary.evaluationCount << ",\n"
                  << "    \"llm_runs\": " << summary.llmRunCount << ",\n"
                  << "    \"open_positions\": " << summary.openPositionCount << ",\n"
                  << "    \"trades\": " << summary.tradeCount << ",\n"
                  << "    \"jobs\": " << summary.jobCount << "\n"
                  << "  }\n"
                  << "}\n";
        return 0;
    }

    std::cout << "Quantariat Engine Status (" << kVersion << ")\n"
              << "  Config:        " << cfg.loadedFrom << "\n"
              << "  Data dir:      " << cfg.resolvedDataDir() << "\n"
              << "  Database:      " << db.path() << "\n"
              << "  Log file:      " << logger.logFilePath() << "\n"
              << "  Rscript:       OK — " << rCheck.version << "\n"
              << "  Broker mode:   " << summary.ledger.activeMode << "\n"
              << "  Cash / Equity: $" << std::fixed << std::setprecision(2)
              << summary.ledger.cashAvailable << " / $" << summary.ledger.equityTotal << "\n"
              << "  Guardrails:    max " << std::setprecision(0) << (cfg.maxPctPerStock * 100.0)
              << "%/stock, min $" << std::setprecision(2) << cfg.minOrderDollars
              << ", max hold " << cfg.maxHoldHours << "h\n"
              << "  LLM gate:      mode=" << cfg.llmMode
              << ", primary=" << cfg.primaryProvider << "\n"
              << "  Secrets:       backend=" << secrets.backendName() << "\n"
              << "                 GEMINI_API_KEY=" << (hasGemini ? "set" : "missing")
              << ", ANTHROPIC_API_KEY=" << (hasClaude ? "set" : "missing") << "\n"
              << "  DB counts:     universe=" << summary.universeCount
              << " bars=" << summary.barCount
              << " news=" << summary.newsCount
              << " evals=" << summary.evaluationCount
              << " llm_runs=" << summary.llmRunCount
              << " open_pos=" << summary.openPositionCount
              << " trades=" << summary.tradeCount
              << " jobs=" << summary.jobCount << "\n";
    return 0;
}

int runScan(const quantariat::Config& cfg,
            quantariat::Logger& logger,
            int tierNum) {
    auto rCheck = quantariat::RRuntimeCheck::verifyOrDie(cfg.rscriptPath);
    logger.info("scan", "Starting tier " + std::to_string(tierNum) + " scan; " + rCheck.version);

    quantariat::SqliteDatabase db(cfg.databasePath());
    db.initSchema(cfg.startingCash, cfg.activeBrokerMode);

    quantariat::UniverseRepo uRepo(db);
    quantariat::BarRepo bRepo(db);
    quantariat::EvalRepo eRepo(db);

    if (db.countRows("universe") == 0) {
        auto seed = quantariat::UniverseManager::seedBaselineUniverse(cfg.includeTsx);
        for (const auto& entry : seed) {
            uRepo.upsert(entry);
        }
        logger.info("universe", "Seeded baseline universe: " + std::to_string(seed.size()) + " tickers");
    }

    auto tier = tierFromInt(tierNum);
    const int tierLimit = (tierNum == 1) ? cfg.tier1Max : (tierNum == 2 ? cfg.tier2Max : 1000);
    auto tickers = uRepo.listByTier(tier, tierLimit);
    quantariat::YahooSource yahoo(2.0, 2);

    std::vector<quantariat::AlgoBatchItem> batch;
    const int64_t now = quantariat::nowUnixSeconds();

    // Refresh Yahoo Finance USD/CAD FX rate (CAD=X) into bars table for CAD portfolio accounting.
    {
        auto fxBars = yahoo.fetchBars("CAD=X", "1d", now - 14LL * 86400LL);
        if (!fxBars.empty()) {
            uRepo.upsert({"CAD=X", "FX", quantariat::TickerTier::Cold, 0.0, false, now});
            bRepo.upsertBatch("CAD=X", "1d", fxBars);
            logger.info("fx", "Updated USD/CAD (CAD=X) = " + std::to_string(fxBars.back().c));
        }
    }
    for (auto& entry : tickers) {
        auto bars = yahoo.fetchBars(entry.ticker, "1d", now - 380LL * 86400LL);
        if (!bars.empty()) {
            bRepo.upsertBatch(entry.ticker, "1d", bars);
            // Refresh 20-bar average dollar volume so tier rotation reflects current liquidity.
            size_t startIdx = bars.size() > 20 ? bars.size() - 20 : 0;
            double dvolSum = 0.0;
            for (size_t i = startIdx; i < bars.size(); ++i) {
                dvolSum += bars[i].c * bars[i].v;
            }
            if (bars.size() > startIdx) {
                entry.avgDollarVol = dvolSum / static_cast<double>(bars.size() - startIdx);
            }
            entry.lastPolledAt = now;
            uRepo.upsert(entry);
            batch.push_back({entry.ticker, "1d", std::move(bars)});
        }
    }

    if (batch.empty()) {
        std::cout << "quantariat scan --tier=" << tierNum
                  << ": no bar data fetched (check network access or cached DB).\n";
        return 0;
    }

    auto algos = quantariat::AlgoRegistry::scanFolder(cfg.algosDir);
    quantariat::AlgoRunner runner(cfg.rscriptPath);
    std::map<std::string, std::vector<quantariat::AlgoResult>> byTicker;
    std::map<std::string, double> weights;

    for (const auto& algo : algos) {
        if (!algo.enabled) continue;
        weights[algo.id] = algo.weight;
        auto results = runner.runBatch(algo, batch);
        for (const auto& res : results) {
            eRepo.insert(res.ticker, now, res.algoId, res.score, res.confidence,
                         res.side, 0.0,
                         res.diagnostics.count("gkyz_vol") ? res.diagnostics.at("gkyz_vol") : 0.0,
                         res.diagnostics.count("ou_half_life") ? res.diagnostics.at("ou_half_life") : 0.0,
                         res.diagnostics.count("amihud_shock") ? res.diagnostics.at("amihud_shock") : 0.0,
                         res.diagnostics.count("perm_entropy") ? res.diagnostics.at("perm_entropy") : 0.0,
                         res.note);
            byTicker[res.ticker].push_back(res);
        }
    }

    quantariat::CombinerConfig combCfg;
    combCfg.consensusMinPct = cfg.consensusMinPct;
    combCfg.minGkyzVol = cfg.minGkyzVol;
    combCfg.buyEnterThreshold = cfg.buyEnterThreshold;
    combCfg.sellEnterThreshold = -cfg.buyEnterThreshold;
    quantariat::SignalCombiner combiner(combCfg);

    std::cout << "Scan tier " << tierNum << " shortlist (" << byTicker.size() << " tickers):\n";
    for (const auto& [ticker, results] : byTicker) {
        auto combined = combiner.combine(ticker, results, weights);
        std::ostringstream noteOss;
        int parts = 0;
        if (combined.gkyzVol > 0.0) {
            noteOss << "gkyz=" << std::fixed << std::setprecision(1) << (combined.gkyzVol * 100.0) << "%";
            ++parts;
        }
        if (combined.ouHalfLife > 0.0 && combined.ouHalfLife < 900.0) {
            if (parts++) noteOss << " • ";
            noteOss << "ou_hl=" << std::fixed << std::setprecision(1) << combined.ouHalfLife;
        }
        if (combined.amihudShock > 0.0) {
            if (parts++) noteOss << " • ";
            noteOss << "amihud=" << std::fixed << std::setprecision(1) << combined.amihudShock << "x";
        }
        if (combined.permEntropy > 0.0) {
            if (parts++) noteOss << " • ";
            noteOss << "pe=" << std::fixed << std::setprecision(2) << combined.permEntropy;
        }
        std::string note = noteOss.str();
        if (note.empty()) {
            note = std::to_string(results.size()) + " algo(s) scored";
        }
        eRepo.insert(ticker, now, "combined", combined.score, 0.0, combined.verdict,
                     combined.consensus, combined.gkyzVol, combined.ouHalfLife,
                     combined.amihudShock, combined.permEntropy, note);
        std::cout << "  " << std::left << std::setw(10) << ticker
                  << " score=" << std::right << std::setw(7) << std::fixed << std::setprecision(1) << combined.score
                  << " consensus=" << std::setw(4) << std::setprecision(0) << (combined.consensus * 100.0) << "%"
                  << " verdict=" << combined.verdict << "\n";
    }

    // Tier-3 daily scan performs automatic tier rotation across the full active universe:
    // pins open positions in Hot, promotes top active high-vol movers into Hot/Warm, demotes stale names to Cold.
    if (tierNum == 3) {
        quantariat::LedgerRepo lRepo(db);
        std::vector<std::string> openPosTickers;
        for (const auto& p : lRepo.listOpenPositions()) {
            openPosTickers.push_back(p.ticker);
        }

        auto allEvals = eRepo.listLatestCombined(2000);
        std::sort(allEvals.begin(), allEvals.end(),
                  [&](const quantariat::EvaluationRecord& a, const quantariat::EvaluationRecord& b) {
                      auto rankScore = [&](const quantariat::EvaluationRecord& r) {
                          double s = std::abs(r.score);
                          if (cfg.minGkyzVol > 0.0 && r.gkyzVol > 0.0 && r.gkyzVol < cfg.minGkyzVol) s *= 0.25;
                          if (r.amihudShock >= 3.0) s *= 0.2;
                          return s;
                      };
                      return rankScore(a) > rankScore(b);
                  });

        std::vector<std::string> movers;
        const size_t moverQuota = static_cast<size_t>(std::max(25, cfg.tier1Max - static_cast<int>(openPosTickers.size())));
        for (const auto& r : allEvals) {
            if (r.amihudShock >= 3.0) continue;
            if (cfg.minGkyzVol > 0.0 && r.gkyzVol > 0.0 && r.gkyzVol < cfg.minGkyzVol) continue;
            movers.push_back(r.ticker);
            if (movers.size() >= moverQuota) break;
        }

        auto allActive = uRepo.listAllActive();
        quantariat::UniverseManager uMgr(cfg);
        auto rotated = uMgr.assignTiers(allActive, openPosTickers, movers);
        int hotCnt = 0, warmCnt = 0, coldCnt = 0;
        db.transaction([&]() {
            for (const auto& entry : rotated) {
                uRepo.upsert(entry);
                if (entry.tier == quantariat::TickerTier::Hot) ++hotCnt;
                else if (entry.tier == quantariat::TickerTier::Warm) ++warmCnt;
                else ++coldCnt;
            }
        });
        const std::string rotMsg = "Tier-3 rotation complete: hot=" + std::to_string(hotCnt) +
                                   ", warm=" + std::to_string(warmCnt) +
                                   ", cold=" + std::to_string(coldCnt) +
                                   " (pinned " + std::to_string(openPosTickers.size()) + " open position(s))";
        std::cout << rotMsg << "\n";
        logger.info("universe", rotMsg);
    }
    return 0;
}

int runDaemon(quantariat::Config& cfg,
              quantariat::Logger& logger,
              const std::string& selfBinary) {
    auto rCheck = quantariat::RRuntimeCheck::verifyOrDie(cfg.rscriptPath);
    logger.info("daemon", "Starting daemon (" + std::string(kVersion) + "); " + rCheck.version);

    quantariat::SqliteDatabase db(cfg.databasePath());
    db.initSchema(cfg.startingCash, cfg.activeBrokerMode);
    if (int64_t pruned = db.pruneOldEvaluations(14); pruned > 0) {
        logger.info("db", "Pruned " + std::to_string(pruned) + " evaluation row(s) older than 14 days");
    }
    // Clean up any orphaned 'running' job rows left over from a previous daemon instance.
    db.exec("UPDATE jobs SET status='killed', exit_code=-1, "
            "summary=CASE WHEN summary='' THEN 'Interrupted by daemon restart' ELSE summary END "
            "WHERE status='running';");

    // Reload universe CSV from disk on startup unless user is in 'custom' mode (DB is source of truth).
    const std::string universeMode = quantariat::UniverseManager::readSourceMode(cfg);
    if (universeMode == "limited" || universeMode == "full") {
        const std::string csvPath = quantariat::UniverseManager::resolvePresetCsvPath(cfg, universeMode);
        if (!csvPath.empty()) {
            auto entries = quantariat::UniverseManager::loadFromCsvFile(csvPath, cfg.includeTsx);
            if (!entries.empty()) {
                quantariat::UniverseRepo uRepo(db);
                db.transaction([&]() {
                    uRepo.deactivateAll();
                    for (const auto& entry : entries) {
                        uRepo.upsert(entry);
                    }
                });
                logger.info("universe", "Reloaded " + std::to_string(entries.size()) +
                                        " tickers from disk (" + universeMode + ": " + csvPath + ")");
            }
        }
    } else {
        logger.info("universe", "Universe mode is 'custom' — keeping SQLite DB as source of truth");
    }

    quantariat::SecretsStore secrets;
    quantariat::JobRepo jobRepo(db);
    quantariat::ProcessRunner runner(selfBinary);
    quantariat::Scheduler scheduler;

    scheduler.registerJob({"scan-tier1", "scan", {"--tier=1"}, cfg.tier1IntervalSec, cfg.tier1Enabled, 0, ""});
    scheduler.registerJob({"scan-tier2", "scan", {"--tier=2"}, cfg.tier2IntervalSec, cfg.tier2Enabled, 0, ""});
    scheduler.registerJob({"scan-tier3-am", "scan", {"--tier=3"}, 86400, cfg.tier3AmEnabled, 0, cfg.tier3AmEt});
    scheduler.registerJob({"scan-tier3-mid", "scan", {"--tier=3"}, 86400, cfg.tier3MidEnabled, 0, cfg.tier3MidEt});
    scheduler.registerJob({"scan-tier3", "scan", {"--tier=3"}, 86400, false, 0, ""});
    scheduler.registerJob({"llm-gate", "llm-gate", {}, cfg.llmIntervalSec,
                           cfg.llmScheduleEnabled && cfg.activeBrokerMode == "paper", 0, ""});
    scheduler.registerJob({"publish", "publish", {}, cfg.publishIntervalSec, cfg.publishEnabled, 0, ""});
    scheduler.registerJob({"news-refresh", "news-refresh", {}, cfg.newsIntervalSec, cfg.newsScheduleEnabled, 0, ""});
    scheduler.registerJob({"options-refresh", "options-refresh", {}, cfg.optionsIntervalSec, cfg.optionsEnabled, 0, ""});

    std::atomic<bool> paused{false};
    gStopDaemon.store(false);
    std::signal(SIGINT, handleSignal);
    std::signal(SIGTERM, handleSignal);
#if defined(SIGPIPE)
    std::signal(SIGPIPE, SIG_IGN);
#endif

    std::map<int, int64_t> pidToJobRowId;
    std::map<int, std::string> pidToTickersSummary;
    std::map<int, std::string> pidToLogPath;

    auto describeJobTickers = [&](const std::string& jobId) -> std::string {
        auto dbLock = db.lock();
        quantariat::UniverseRepo uRepo(db);
        int tierNum = (jobId == "scan-tier1") ? 1 :
                      (jobId == "scan-tier2") ? 2 :
                      (jobId == "scan-tier3" || jobId == "scan-tier3-am" || jobId == "scan-tier3-mid") ? 3 : 0;
        if (tierNum == 0) return jobId;
        const int lim = (tierNum == 1) ? cfg.tier1Max : (tierNum == 2 ? cfg.tier2Max : 1000);
        auto entries = uRepo.listByTier(tierFromInt(tierNum), lim);
        if (entries.empty()) return "No active tickers in tier " + std::to_string(tierNum);
        std::ostringstream oss;
        oss << entries.size() << " tickers: ";
        const size_t showMax = 10;
        for (size_t i = 0; i < entries.size() && i < showMax; ++i) {
            if (i > 0) oss << ", ";
            oss << entries[i].ticker;
        }
        if (entries.size() > showMax) {
            oss << " (+" << (entries.size() - showMax) << " more)";
        }
        return oss.str();
    };

    auto spawnJob = [&](const std::string& jobId, bool scheduled) -> bool {
        for (const auto& spec : scheduler.jobs()) {
            if (spec.id == jobId) {
                std::vector<std::string> args = spec.args;
                if (scheduled && spec.id == "options-refresh") {
                    args.push_back("--scheduled");
                }
                if (!cfg.loadedFrom.empty() && cfg.loadedFrom[0] != '<') {
                    args.push_back("--config");
                    args.push_back(cfg.loadedFrom);
                }
                args.push_back("--data-dir");
                args.push_back(cfg.resolvedDataDir());
                const std::string tickersSummary = describeJobTickers(spec.id);
                const int64_t startTs = quantariat::nowUnixSeconds();
                const std::string jobLogPath =
                    (std::filesystem::path(cfg.logsDir()) / "jobs" /
                     (spec.id + "_" + std::to_string(startTs) + ".log")).string();
                int pid = runner.spawnSelf(spec.id, spec.subcommand, args, jobLogPath);
                if (pid > 0) {
                    int64_t rowId = 0;
                    {
                        auto dbLock = db.lock();
                        rowId = jobRepo.startJob(spec.id, pid, startTs,
                                                 "Analyzing " + tickersSummary);
                    }
                    pidToJobRowId[pid] = rowId;
                    pidToTickersSummary[pid] = tickersSummary;
                    pidToLogPath[pid] = jobLogPath;
                    scheduler.markRun(spec.id, startTs);
                    return true;
                }
            }
        }
        return false;
    };

    auto runJobFn = [&](const std::string& jobId) -> bool {
        return spawnJob(jobId, false);
    };

    auto killJobFn = [&](int pid) -> bool {
        if (runner.killProcess(pid)) {
            return true;
        }
        // If PID is already gone / stale from a previous run, clean up its DB row instead of 400.
        if (pid > 0 && ::kill(static_cast<pid_t>(pid), 0) != 0) {
            auto dbLock = db.lock();
            db.exec("UPDATE jobs SET status='killed', exit_code=-1, finished_at=" +
                    std::to_string(quantariat::nowUnixSeconds()) +
                    ", summary='Cleared stale/finished job' WHERE pid=" +
                    std::to_string(pid) + " AND status='running';");
            return true;
        }
        return false;
    };

    auto jobLogFn = [&](int pid) -> std::string {
        std::string path;
        auto it = pidToLogPath.find(pid);
        if (it != pidToLogPath.end()) {
            path = it->second;
        } else {
            // Fall back to disk lookup for jobs from previous daemon runs
            for (const auto& j : jobRepo.listRecent(100)) {
                if (j.pid == pid) {
                    auto candidate = std::filesystem::path(cfg.logsDir()) / "jobs" /
                                     (j.jobName + "_" + std::to_string(j.startedAt) + ".log");
                    if (std::filesystem::exists(candidate)) {
                        path = candidate.string();
                        break;
                    }
                }
            }
        }
        if (path.empty()) return "";
        std::ifstream in(path);
        if (!in.is_open()) return "";
        std::ostringstream oss;
        oss << in.rdbuf();
        std::string content = oss.str();
        constexpr size_t kMaxBytes = 32768;
        if (content.size() > kMaxBytes) {
            return content.substr(content.size() - kMaxBytes);
        }
        return content;
    };

    auto runBacktestFn = [&](const std::vector<std::string>& btArgs,
                             const std::string& summaryLabel,
                             std::string* errorOut) -> int {
        for (const auto& ap : runner.listActive()) {
            if (ap.jobId == "backtest") {
                if (errorOut) *errorOut = "A backtest job is already running (PID " + std::to_string(ap.pid) + ")";
                return -1;
            }
        }
        std::vector<std::string> fullArgs = btArgs;
        if (!cfg.loadedFrom.empty() && cfg.loadedFrom[0] != '<') {
            fullArgs.push_back("--config");
            fullArgs.push_back(cfg.loadedFrom);
        }
        fullArgs.push_back("--data-dir");
        fullArgs.push_back(cfg.resolvedDataDir());

        const int64_t startTs = quantariat::nowUnixSeconds();
        const std::string jobLogPath =
            (std::filesystem::path(cfg.logsDir()) / "jobs" /
             ("backtest_" + std::to_string(startTs) + ".log")).string();
        int pid = runner.spawnSelf("backtest", "backtest", fullArgs, jobLogPath);
        if (pid <= 0) {
            if (errorOut) *errorOut = "Failed to spawn quantariat backtest process";
            return -1;
        }
        int64_t rowId = 0;
        {
            auto dbLock = db.lock();
            rowId = jobRepo.startJob("backtest", pid, startTs, summaryLabel);
        }
        pidToJobRowId[pid] = rowId;
        pidToTickersSummary[pid] = summaryLabel;
        pidToLogPath[pid] = jobLogPath;
        return pid;
    };

    quantariat::LocalApiServer api(cfg, db, secrets, logger, paused,
                                   runJobFn, killJobFn, jobLogFn, runBacktestFn);
    const std::string sockPath = quantariat::LocalApiServer::defaultSocketPath(cfg);

    std::thread apiThread([&]() {
        api.serveUnixSocket(sockPath, gStopDaemon);
    });

    std::cout << "quantariat daemon running. Socket: " << sockPath << "\n";
    while (!gStopDaemon.load()) {
        auto finished = runner.reapFinished();
        for (const auto& f : finished) {
            std::string statusStr = f.killed ? "killed" : (f.exitCode == 0 ? "ok" : "error");
            std::string tSum = pidToTickersSummary.count(f.pid) ? pidToTickersSummary[f.pid] : "";
            std::string doneMsg = (f.killed ? "Killed — " : (f.exitCode == 0 ? "Completed — " : "Failed (exit " + std::to_string(f.exitCode) + ") — ")) + tSum;
            if (pidToJobRowId.count(f.pid)) {
                auto dbLock = db.lock();
                jobRepo.finishJob(pidToJobRowId[f.pid], quantariat::nowUnixSeconds(),
                                  f.exitCode, statusStr, doneMsg);
                pidToJobRowId.erase(f.pid);
            }
            pidToTickersSummary.erase(f.pid);
            logger.info("daemon", "Job " + f.jobId + " pid=" + std::to_string(f.pid) +
                                  " exited code=" + std::to_string(f.exitCode));
        }
        if (!paused.load()) {
            // Keep scheduler aligned with runtime UI toggles & timings saved via LocalApiServer.
            scheduler.updateJob("scan-tier1", cfg.tier1IntervalSec, cfg.tier1Enabled);
            scheduler.updateJob("scan-tier2", cfg.tier2IntervalSec, cfg.tier2Enabled);
            scheduler.updateJob("scan-tier3-am", 86400, cfg.tier3AmEnabled, cfg.tier3AmEt);
            scheduler.updateJob("scan-tier3-mid", 86400, cfg.tier3MidEnabled, cfg.tier3MidEt);
            scheduler.updateJob("news-refresh", cfg.newsIntervalSec, cfg.newsScheduleEnabled);
            scheduler.updateJob("options-refresh", cfg.optionsIntervalSec, cfg.optionsEnabled);
            scheduler.updateJob("llm-gate", cfg.llmIntervalSec,
                                cfg.llmScheduleEnabled && cfg.activeBrokerMode == "paper");
            scheduler.updateJob("publish", cfg.publishIntervalSec, cfg.publishEnabled);

            const int64_t nowTs = quantariat::nowUnixSeconds();
            const bool inWindow = !cfg.activeWindowEnabled ||
                                  quantariat::Scheduler::isWithinActiveWindow(
                                      nowTs, cfg.activeWindowStartEt, cfg.activeWindowEndEt,
                                      cfg.activeWindowWeekdaysOnly);
            if (inWindow) {
                for (const auto& due : scheduler.dueJobs(nowTs)) {
                    // Skip automatic spawns if job already running (also guard scan-tier3-am/mid overlap)
                    bool running = false;
                    for (const auto& ap : runner.listActive()) {
                        if (ap.jobId == due.id) running = true;
                        if ((due.id == "scan-tier3-am" || due.id == "scan-tier3-mid") &&
                            (ap.jobId == "scan-tier3-am" || ap.jobId == "scan-tier3-mid" || ap.jobId == "scan-tier3")) {
                            running = true;
                        }
                    }
                    if (!running) {
                        spawnJob(due.id, true);
                    }
                }
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
    }

    if (apiThread.joinable()) apiThread.join();
    logger.info("daemon", "Daemon stopped cleanly");
    return 0;
}

int refreshNewsForTickers(const quantariat::Config& cfg,
                          quantariat::SqliteDatabase& db,
                          quantariat::Logger& logger,
                          const std::vector<std::string>& tickers) {
    if (!cfg.yahooNewsEnabled && !cfg.rssEnabled) {
        return 0;
    }
    quantariat::NewsRepo nRepo(db);
    const int64_t nowTs = quantariat::nowUnixSeconds();
    const int64_t sinceUnix = nowTs - static_cast<int64_t>(std::max(1, cfg.newsLookbackHours)) * 3600;
    int totalSaved = 0;

    if (cfg.yahooNewsEnabled) {
        quantariat::YahooNewsSource yahooNews;
        int yahooCount = 0;
        for (const auto& t : tickers) {
            if (t.empty() || t == "MARKET") continue;
            auto items = yahooNews.fetchHeadlines(t, sinceUnix);
            for (const auto& h : items) {
                nRepo.insertIgnore(h);
                ++yahooCount;
            }
        }
        totalSaved += yahooCount;
        logger.info("news", "Yahoo news fetched " + std::to_string(yahooCount) +
                            " headline(s) across " + std::to_string(tickers.size()) + " ticker(s)");
    }

    if (cfg.rssEnabled && !cfg.rssFeeds.empty()) {
        quantariat::RssNewsSource rssNews(cfg.rssFeeds);
        auto items = rssNews.fetchAllClassified(tickers, sinceUnix, cfg.includeGeneralMacro);
        for (const auto& h : items) {
            nRepo.insertIgnore(h);
        }
        totalSaved += static_cast<int>(items.size());
        logger.info("news", "RSS news fetched " + std::to_string(items.size()) +
                            " classified headline(s) from " + std::to_string(cfg.rssFeeds.size()) + " feed(s)");
    }
    return totalSaved;
}

int runNewsRefresh(const quantariat::Config& cfg, quantariat::Logger& logger) {
    quantariat::SqliteDatabase db(cfg.databasePath());
    db.initSchema(cfg.startingCash, cfg.activeBrokerMode);
    quantariat::EvalRepo eRepo(db);
    quantariat::UniverseRepo uRepo(db);

    std::vector<std::string> tickers;
    for (const auto& e : eRepo.listLatestCombined(15)) {
        tickers.push_back(e.ticker);
    }
    if (tickers.empty()) {
        for (const auto& u : uRepo.listAllActive()) {
            tickers.push_back(u.ticker);
            if (tickers.size() >= 15) break;
        }
    }

    int count = refreshNewsForTickers(cfg, db, logger, tickers);
    std::cout << "quantariat news-refresh: processed " << count
              << " headline(s) for " << tickers.size() << " ticker(s)"
              << (cfg.rssEnabled ? " + RSS feeds" : "") << "\n";
    return 0;
}

int runOptionsRefresh(const quantariat::Config& cfg, quantariat::Logger& logger, bool scheduled) {
    if (!cfg.optionsEnabled && scheduled) {
        std::cout << "quantariat options-refresh: disabled in config.\n";
        return 0;
    }
    const int64_t nowTs = quantariat::nowUnixSeconds();
    if (scheduled && cfg.optionsOnlyMarketHours && quantariat::MarketHours::isOffHours(nowTs)) {
        const std::string msg = "Skipped scheduled options refresh (outside regular US market hours: " +
                                quantariat::MarketHours::formatEasternTime(nowTs) + ")";
        std::cout << "quantariat options-refresh: " << msg << "\n";
        logger.info("options", msg);
        return 0;
    }

    quantariat::SqliteDatabase db(cfg.databasePath());
    db.initSchema(cfg.startingCash, cfg.activeBrokerMode);
    quantariat::EvalRepo eRepo(db);
    quantariat::UniverseRepo uRepo(db);
    quantariat::OptionsRepo oRepo(db);

    const size_t maxTickers = static_cast<size_t>(std::max(1, cfg.optionsMaxTickers));
    std::vector<std::string> tickers;
    for (const auto& e : eRepo.listLatestCombined(static_cast<int>(maxTickers * 2))) {
        if (!quantariat::YahooOptionsSource::isSupportedTicker(e.ticker)) continue;
        if (std::find(tickers.begin(), tickers.end(), e.ticker) == tickers.end()) {
            tickers.push_back(e.ticker);
        }
        if (tickers.size() >= maxTickers) break;
    }
    if (tickers.empty()) {
        for (const auto& u : uRepo.listAllActive()) {
            if (!quantariat::YahooOptionsSource::isSupportedTicker(u.ticker)) continue;
            tickers.push_back(u.ticker);
            if (tickers.size() >= maxTickers) break;
        }
    }

    const std::string cookiePath =
        (std::filesystem::path(cfg.resolvedDataDir()) / "yahoo_options_cookies.txt").string();
    quantariat::YahooOptionsSource src(cookiePath);

    int fetched = 0;
    int skipped = 0;
    for (size_t i = 0; i < tickers.size(); ++i) {
        auto snap = src.fetchSummary(tickers[i]);
        if (src.lastWasRateLimited()) {
            logger.warn("options", "Yahoo options rate-limited (HTTP 429) on " + tickers[i] +
                                   "; stopping early after " + std::to_string(fetched) + " ticker(s)");
            std::cout << "Rate-limited (HTTP 429) on " << tickers[i] << " — stopping early.\n";
            break;
        }
        if (snap.has_value()) {
            oRepo.insert(*snap);
            ++fetched;
            std::cout << "  " << snap->ticker
                      << " calls=" << snap->callVolume
                      << " puts=" << snap->putVolume
                      << " call_oi=" << snap->callOpenInterest
                      << " put_oi=" << snap->putOpenInterest;
            if (snap->putCallRatio >= 0.0) {
                std::cout << " pc=" << std::fixed << std::setprecision(2) << snap->putCallRatio;
            }
            if (snap->atmImpliedVol > 0.0) {
                std::cout << " iv=" << std::fixed << std::setprecision(1) << (snap->atmImpliedVol * 100.0) << "%";
            }
            std::cout << "\n";
        } else {
            ++skipped;
        }
        if (i + 1 < tickers.size()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(300));
        }
    }

    const std::string summary = "Options refresh (" + cfg.optionsProvider + "): saved " +
                                std::to_string(fetched) + "/" + std::to_string(tickers.size()) +
                                " US ticker(s) (skipped=" + std::to_string(skipped) + ")";
    std::cout << "quantariat options-refresh: " << summary << "\n";
    logger.info("options", summary);
    return 0;
}

int runLlmGate(const quantariat::Config& cfg, quantariat::Logger& logger) {
    quantariat::RRuntimeCheck::verifyOrDie(cfg.rscriptPath);
    quantariat::SqliteDatabase db(cfg.databasePath());
    db.initSchema(cfg.startingCash, cfg.activeBrokerMode);

    quantariat::EvalRepo eRepo(db);
    quantariat::NewsRepo nRepo(db);
    quantariat::LedgerRepo lRepo(db);
    quantariat::LlmAuditRepo aRepo(db);

    auto shortlist = eRepo.listLatestCombined(15);
    if (shortlist.empty()) {
        std::cout << "quantariat llm-gate: no shortlisted evaluations yet. Run 'quantariat scan' first.\n";
        return 0;
    }

    std::vector<std::string> shortlistTickers;
    shortlistTickers.reserve(shortlist.size());
    for (const auto& e : shortlist) {
        shortlistTickers.push_back(e.ticker);
    }
    const int fetchedNews = refreshNewsForTickers(cfg, db, logger, shortlistTickers);
    if (fetchedNews > 0) {
        std::cout << "Fetched " << fetchedNews << " headline(s) before LLM Gate.\n";
    }

    std::map<std::string, std::vector<quantariat::Headline>> newsByTicker;
    const int perTickerCap = std::max(1, cfg.maxHeadlinesPerTicker);
    for (const auto& e : shortlist) {
        newsByTicker[e.ticker] = nRepo.listRecent(e.ticker, perTickerCap);
    }
    if (cfg.includeGeneralMacro && cfg.maxMarketHeadlines > 0) {
        newsByTicker["MARKET"] = nRepo.listRecent("MARKET", cfg.maxMarketHeadlines);
    }

    std::vector<std::shared_ptr<quantariat::ILlmClient>> clients;
    if (cfg.agyEnabled) {
        if (cfg.agyModels.empty()) {
            clients.push_back(std::make_shared<quantariat::CliLlmClient>("agy", cfg.agyPath));
        } else {
            for (const auto& modelId : cfg.agyModels) {
                clients.push_back(std::make_shared<quantariat::CliLlmClient>(
                    "agy:" + modelId, cfg.agyPath, nullptr, modelId));
            }
        }
    }
    if (cfg.claudeEnabled) {
        if (cfg.claudeModels.empty()) {
            clients.push_back(std::make_shared<quantariat::CliLlmClient>("claude", cfg.claudePath));
        } else {
            for (const auto& modelId : cfg.claudeModels) {
                clients.push_back(std::make_shared<quantariat::CliLlmClient>(
                    "claude:" + modelId, cfg.claudePath, nullptr, modelId));
            }
        }
    }
    if (cfg.lmstudioEnabled) {
        for (const auto& modelId : cfg.lmstudioModels) {
            if (!modelId.empty()) {
                clients.push_back(std::make_shared<quantariat::LmStudioClient>(
                    cfg.lmstudioEndpoint, modelId));
            }
        }
    }
    if (clients.empty()) {
        std::cerr << "[ERROR] No LLM models enabled. Enable at least one model under Antigravity, Claude Code, or LM Studio in LLM Gate settings.\n";
        return 1;
    }

    // Place user-selected trader_model at index 0 so it acts as TRADER in single/critic modes.
    if (!cfg.traderModel.empty()) {
        auto it = std::find_if(clients.begin(), clients.end(),
                               [&](const std::shared_ptr<quantariat::ILlmClient>& c) {
                                   const std::string name = c->providerName();
                                   return name == cfg.traderModel ||
                                          name == "agy:" + cfg.traderModel ||
                                          name == "claude:" + cfg.traderModel ||
                                          name == "lmstudio:" + cfg.traderModel;
                               });
        if (it != clients.end() && it != clients.begin()) {
            std::rotate(clients.begin(), it, it + 1);
        }
    }

    quantariat::UniverseRepo uRepo(db);
    std::map<std::string, std::string> exchangeByTicker;
    for (const auto& ue : uRepo.listAllActive()) {
        exchangeByTicker[ue.ticker] = ue.exchange;
    }
    const int64_t gateNow = quantariat::nowUnixSeconds();
    std::string effectiveMode = cfg.llmMode;
    auto effectiveClients = clients;

    if (cfg.reducedLlmOffHours && quantariat::MarketHours::isOffHours(gateNow)) {
        const size_t beforeCount = shortlist.size();
        std::vector<quantariat::EvaluationRecord> openShortlist;
        openShortlist.reserve(shortlist.size());
        for (const auto& e : shortlist) {
            std::string ex;
            auto it = exchangeByTicker.find(e.ticker);
            if (it != exchangeByTicker.end()) ex = it->second;
            if (quantariat::MarketHours::status(e.ticker, ex, gateNow).isOpen) {
                openShortlist.push_back(e);
            }
        }
        effectiveMode = "single";
        if (effectiveClients.size() > 1) {
            effectiveClients.resize(1);
        }
        if (openShortlist.empty()) {
            const std::string msg =
                "Off-hours reduced mode (" + quantariat::MarketHours::formatEasternTime(gateNow) +
                "): 0/" + std::to_string(beforeCount) + " shortlist tickers open — skipping LLM call.";
            std::cout << "quantariat llm-gate: " << msg << "\n";
            logger.info("llm-gate", msg);
            return 0;
        }
        shortlist = std::move(openShortlist);
        const std::string msg =
            "Off-hours reduced mode (" + quantariat::MarketHours::formatEasternTime(gateNow) +
            "): using single trader model (" + effectiveClients[0]->providerName() +
            ") on " + std::to_string(shortlist.size()) + "/" + std::to_string(beforeCount) +
            " open-market candidate(s).";
        std::cout << msg << "\n";
        logger.info("llm-gate", msg);
    }

    quantariat::OptionsRepo oRepo(db);
    std::map<std::string, quantariat::OptionsSnapshot> optionsByTicker;
    std::map<std::string, std::vector<quantariat::AlgoScoreSummary>> algoScoresByTicker;
    for (const auto& e : shortlist) {
        auto opt = oRepo.latestForTicker(e.ticker);
        if (opt.has_value() && (gateNow - opt->snapshotTime) <= 86400) {
            optionsByTicker[e.ticker] = *opt;
        }
        algoScoresByTicker[e.ticker] = eRepo.listLatestAlgoScores(e.ticker);
    }

    quantariat::NewsPromptLimits newsLimits;
    newsLimits.includeGeneralMacro = cfg.includeGeneralMacro;
    newsLimits.maxHeadlinesPerTicker = cfg.maxHeadlinesPerTicker;
    newsLimits.maxMarketHeadlines = cfg.maxMarketHeadlines;
    newsLimits.newsCharBudget = cfg.newsCharBudget;

    quantariat::LlmGate gate(effectiveMode, effectiveClients, &aRepo);
    auto res = gate.evaluateShortlist(
        shortlist, newsByTicker, lRepo.getState(), lRepo.listOpenPositions(),
        gateNow, &exchangeByTicker, newsLimits, &optionsByTicker, &algoScoresByTicker);
    logger.info("llm-gate", "Completed run id=" + std::to_string(res.auditRunId) +
                            " proposals=" + std::to_string(res.proposals.size()));

    std::cout << "=== INPUT SHORTLIST (" << shortlist.size() << " tickers) ===\n";
    for (const auto& e : shortlist) {
        std::cout << "  " << e.ticker << " score=" << std::fixed << std::setprecision(1) << e.score
                  << " verdict=" << e.verdict << " (" << e.note << ")\n";
    }
    std::cout << "\n=== PROVIDER RESPONSES ===\n";
    for (const auto& r : res.rawResponses) {
        std::cout << "[" << r.provider << "] ok=" << (r.ok ? "true" : "false") << "\n";
        if (!r.ok && !r.error.empty()) {
            std::cout << "ERROR: " << r.error << "\n";
        } else if (!r.text.empty()) {
            std::cout << r.text << "\n";
        }
    }
    std::cout << "\nquantariat llm-gate (mode=" << cfg.llmMode
              << ", audit_id=" << res.auditRunId << "): "
              << res.proposals.size() << " approved proposal(s)\n";
    for (const auto& p : res.proposals) {
        std::cout << "  " << p.side << " " << p.ticker
                  << " $" << std::fixed << std::setprecision(2) << p.targetDollars
                  << " — " << p.reason << "\n";
    }

    // Execute approved proposals & max-hold exits automatically in paper mode (base currency: CAD).
    auto ledgerState = lRepo.getState();
    if (ledgerState.activeMode == "paper") {
        quantariat::BarRepo bRepo(db);
        auto fxBars = bRepo.getRecent("CAD=X", "1d", 1);
        const double usdCadRate = (!fxBars.empty() && fxBars.back().c > 0.0) ? fxBars.back().c : 1.40;
        quantariat::PaperBroker paperBroker(lRepo, cfg.paperSlippageBps,
                                            [&](const std::string& ticker) -> quantariat::Quote {
                                                auto bars = bRepo.getRecent(ticker, "1d", 1);
                                                if (bars.empty()) {
                                                    return {ticker, 0.0, 0.0, 0.0, 0};
                                                }
                                                const bool isCad = ticker.size() > 3 &&
                                                                   ticker.substr(ticker.size() - 3) == ".TO";
                                                const double pxCad = bars.back().c * (isCad ? 1.0 : usdCadRate);
                                                // Use current execution time so max_hold / min_hold measure actual hold duration.
                                                return {ticker, pxCad, pxCad, pxCad, quantariat::nowUnixSeconds()};
                                            });
        quantariat::GuardrailConfig gCfg;
        gCfg.maxPctPerStock = cfg.maxPctPerStock;
        gCfg.minOrderDollars = cfg.minOrderDollars;
        gCfg.minHoldHours = cfg.minHoldHours;
        gCfg.maxHoldHours = cfg.maxHoldHours;
        gCfg.maxOpenPositions = cfg.maxOpenPositions;
        gCfg.maxNewBuysPerDay = cfg.maxNewBuysPerDay;
        gCfg.minGkyzVol = cfg.minGkyzVol;
        quantariat::RiskGuardrails guardrails(gCfg);

        auto execSummary = quantariat::PaperTradeExecutor::execute(
            res.proposals, shortlist, lRepo, paperBroker, guardrails,
            quantariat::nowUnixSeconds(), cfg.blockClosedMarketTrades, &exchangeByTicker);
        std::cout << "\n=== PAPER EXECUTIONS (buys=" << execSummary.buys
                  << ", sells=" << execSummary.sells
                  << ", skipped=" << execSummary.skipped << ") ===\n";
        for (const auto& line : execSummary.lines) {
            std::cout << "  " << line << "\n";
            logger.info("paper-exec", line);
        }
    }
    return 0;
}

int runPublish(const quantariat::Config& cfg, quantariat::Logger& logger, bool dryRun) {
    quantariat::SqliteDatabase db(cfg.databasePath());
    db.initSchema(cfg.startingCash, cfg.activeBrokerMode);
    quantariat::GitSitePublisher publisher;
    auto res = publisher.publishSnapshot(db, cfg, dryRun);
    logger.info("publish", res.message);
    std::cout << "quantariat publish: " << res.message << "\n";
    return res.ok ? 0 : 1;
}

int runSyncBroker(const quantariat::Config& cfg, quantariat::Logger& logger) {
    quantariat::SqliteDatabase db(cfg.databasePath());
    db.initSchema(cfg.startingCash, cfg.activeBrokerMode);
    quantariat::LedgerRepo lRepo(db);
    auto state = lRepo.getState();
    auto report = quantariat::BrokerReconciler::syncDaily(
        lRepo, state.cashAvailable, quantariat::nowUnixSeconds());
    logger.info("sync-broker", report.note);
    std::cout << "quantariat sync-broker (" << state.activeMode << "): " << report.note << "\n";
    return report.ok ? 0 : 1;
}

int runBacktestCommand(const quantariat::Config& cfg,
                       quantariat::Logger& logger,
                       const std::vector<std::string>& extras,
                       int tier) {
    auto hasFlag = [&](const std::string& f) {
        return std::find(extras.begin(), extras.end(), f) != extras.end();
    };
    auto getOpt = [&](const std::string& name, const std::string& defVal = "") -> std::string {
        const std::string prefix = name + "=";
        for (size_t i = 0; i < extras.size(); ++i) {
            if (extras[i] == name && i + 1 < extras.size()) return extras[i + 1];
            if (extras[i].rfind(prefix, 0) == 0) return extras[i].substr(prefix.size());
        }
        return defVal;
    };
    auto splitComma = [](const std::string& s) {
        std::vector<std::string> out;
        std::string cur;
        for (char c : s) {
            if (c == ',') {
                if (!cur.empty()) out.push_back(cur);
                cur.clear();
            } else if (c != ' ' && c != '\t') {
                cur.push_back(c);
            }
        }
        if (!cur.empty()) out.push_back(cur);
        return out;
    };

    quantariat::SqliteDatabase db(cfg.databasePath());
    db.initSchema(cfg.startingCash, cfg.activeBrokerMode);

    // Legacy FIFO paper-trade summary mode.
    if (hasFlag("--paper-summary")) {
        quantariat::LedgerRepo lRepo(db);
        auto trades = lRepo.listRecentTrades(5000);
        std::reverse(trades.begin(), trades.end());
        auto summary = quantariat::ValidationReport::compute(trades);
        std::string text = quantariat::ValidationReport::formatText(summary);
        logger.info("backtest", "Computed paper-trade validation summary over " +
                                    std::to_string(trades.size()) + " fills");
        std::cout << text;
        return 0;
    }

    quantariat::BacktestConfig bt;
    const int64_t nowTs = quantariat::nowUnixSeconds();
    std::string fromStr = getOpt("--from");
    std::string toStr = getOpt("--to");
    bt.toUnix = toStr.empty() ? nowTs : quantariat::BacktestMetrics::parseDateUtc(toStr);
    bt.fromUnix = fromStr.empty() ? (bt.toUnix - 365LL * 86400LL)
                                  : quantariat::BacktestMetrics::parseDateUtc(fromStr);

    std::string fillStr = getOpt("--fill-mode", "open");
    bt.fillMode = (fillStr == "close") ? quantariat::FillMode::SameClose
                                       : quantariat::FillMode::NextOpen;
    std::string tieStr = getOpt("--tie-break", "stop");
    bt.tieBreak = (tieStr == "target") ? quantariat::TieBreakMode::TargetFirst
                                       : quantariat::TieBreakMode::StopFirst;
    bt.wholeShares = hasFlag("--whole-shares");
    bt.useCache = !hasFlag("--no-cache");
    bt.cacheDir = (std::filesystem::path(cfg.resolvedDataDir()) / "backtest_cache").string();
    bt.algosDir = cfg.algosDir;
    bt.rscriptPath = cfg.rscriptPath;

    bt.startingCash = std::stod(getOpt("--starting-cash", std::to_string(cfg.startingCash)));
    bt.slippageBps = std::stod(getOpt("--slippage-bps", std::to_string(cfg.paperSlippageBps)));
    bt.smallCapSlippageBps = std::stod(getOpt("--small-cap-slippage-bps",
                                              std::to_string(cfg.smallCapSlippageBps)));
    bt.benchmarkTicker = getOpt("--benchmark", "SPY");

    bt.combiner.consensusMinPct = std::stod(getOpt("--consensus-min-pct", std::to_string(cfg.consensusMinPct)));
    bt.combiner.minGkyzVol = std::stod(getOpt("--min-gkyz-vol", std::to_string(cfg.minGkyzVol)));
    bt.combiner.buyEnterThreshold = std::stod(getOpt("--buy-threshold", std::to_string(cfg.buyEnterThreshold)));
    bt.combiner.buyExitThreshold = std::stod(getOpt("--buy-exit-threshold", std::to_string(bt.combiner.buyExitThreshold)));
    bt.guardrails.maxPctPerStock = std::stod(getOpt("--max-pct-per-stock", std::to_string(cfg.maxPctPerStock)));
    bt.guardrails.minOrderDollars = cfg.minOrderDollars;
    bt.guardrails.minHoldHours = std::stoi(getOpt("--min-hold-hours", std::to_string(cfg.minHoldHours)));
    bt.guardrails.maxHoldHours = std::stoi(getOpt("--max-hold-hours", std::to_string(cfg.maxHoldHours)));
    bt.guardrails.maxOpenPositions = std::stoi(getOpt("--max-open-positions", std::to_string(cfg.maxOpenPositions)));
    bt.guardrails.maxNewBuysPerDay = std::stoi(getOpt("--max-new-buys", std::to_string(cfg.maxNewBuysPerDay)));
    bt.guardrails.minGkyzVol = bt.combiner.minGkyzVol;

    // Optional per-algo weight overrides: --weights fip_trend_quality.R=1.2,gkyz_squeeze.R=0.0
    std::map<std::string, double> weightOverrides;
    std::string weightsOpt = getOpt("--weights");
    if (!weightsOpt.empty()) {
        for (const auto& pair : splitComma(weightsOpt)) {
            auto eqPos = pair.find('=');
            if (eqPos != std::string::npos) {
                std::string k = pair.substr(0, eqPos);
                double v = std::stod(pair.substr(eqPos + 1));
                weightOverrides[k] = v;
            }
        }
    }

    bt.runAbV2 = hasFlag("--ab-v2");
    bt.runAblation = hasFlag("--ablate");
    bt.runSweep = hasFlag("--sweep");
    bt.runWalkForward = hasFlag("--walk-forward");
    bt.wfTrainDays = std::stoi(getOpt("--train-days", "120"));
    bt.wfTestDays = std::stoi(getOpt("--test-days", "40"));

    // Resolve tickers.
    std::string tickersOpt = getOpt("--tickers");
    if (!tickersOpt.empty()) {
        if (std::filesystem::exists(tickersOpt)) {
            std::ifstream tf(tickersOpt);
            std::string line;
            while (std::getline(tf, line)) {
                auto cols = splitComma(line);
                if (!cols.empty() && cols[0] != "ticker" && cols[0] != "symbol") {
                    bt.tickers.push_back(cols[0]);
                }
            }
        } else {
            bt.tickers = splitComma(tickersOpt);
        }
    } else {
        quantariat::UniverseRepo uRepo(db);
        std::vector<quantariat::UniverseEntry> entries;
        if (tier == 0) {
            entries = uRepo.listAllActive();
            if (entries.empty()) {
                std::string csvPath = quantariat::UniverseManager::resolvePresetCsvPath(cfg, "full");
                if (!csvPath.empty()) {
                    entries = quantariat::UniverseManager::loadFromCsvFile(csvPath, cfg.includeTsx);
                }
            }
        } else {
            auto tierEnum = (tier == 1) ? quantariat::TickerTier::Hot
                            : (tier == 2) ? quantariat::TickerTier::Warm
                                          : quantariat::TickerTier::Cold;
            entries = uRepo.listByTier(tierEnum, 500);
            if (entries.empty()) entries = uRepo.listAllActive();
        }
        for (const auto& e : entries) {
            if (e.ticker != "MARKET") bt.tickers.push_back(e.ticker);
        }
    }

    if (bt.tickers.empty()) {
        std::cerr << "[ERROR] No tickers available for backtest. Pass --tickers AAPL,MSFT or run a scan first.\n";
        return 1;
    }

    // Resolve algorithms directory (works whether run from repo root, code/, or build/).
    std::string algosDir = getOpt("--algos-dir", cfg.algosDir);
    if (!std::filesystem::exists(algosDir)) {
        for (const char* cand : {"algos", "code/algos", "../algos", "../../algos", "../../../algos"}) {
            if (std::filesystem::exists(cand) && std::filesystem::is_directory(cand)) {
                algosDir = cand;
                break;
            }
        }
    }
    bt.algosDir = algosDir;

    auto allAlgos = quantariat::AlgoRegistry::scanFolder(bt.algosDir);
    std::string algosOpt = getOpt("--algos");
    std::vector<quantariat::AlgoMeta> selectedAlgos;
    if (!algosOpt.empty()) {
        auto want = splitComma(algosOpt);
        for (const auto& a : allAlgos) {
            if (std::find(want.begin(), want.end(), a.id) != want.end()) {
                auto copy = a;
                copy.enabled = true;
                selectedAlgos.push_back(std::move(copy));
            }
        }
    } else {
        for (const auto& a : allAlgos) {
            if (a.enabled || (bt.runAbV2 && a.id == "v2_range_reversion.R") ||
                weightOverrides.count(a.id)) {
                auto copy = a;
                auto wit = weightOverrides.find(copy.id);
                if (wit != weightOverrides.end()) {
                    copy.weight = wit->second;
                    copy.enabled = (wit->second > 0.0);
                }
                selectedAlgos.push_back(std::move(copy));
            }
        }
    }
    if (selectedAlgos.empty()) {
        std::cerr << "[ERROR] No matching R algorithms found in " << bt.algosDir << "\n";
        return 1;
    }

    quantariat::BarRepo bRepo(db);
    std::string loadStatus;
    auto data = quantariat::BacktestDriver::loadBars(bRepo, bt, hasFlag("--backfill"), &loadStatus);
    std::cout << loadStatus << "\n";
    logger.info("backtest", loadStatus);

    if (data.barsByTicker.empty()) {
        std::cerr << "[ERROR] No historical 1d bars found. Re-run with --backfill or check tickers.\n";
        return 1;
    }

    std::string runStatus;
    auto tensor = quantariat::BacktestDriver::runAlgos(data, selectedAlgos, bt, &runStatus);
    std::cout << runStatus << "\n";
    logger.info("backtest", runStatus);

    auto report = quantariat::BacktestEngine::runFullReport(data, tensor, bt);
    std::cout << quantariat::BacktestReportWriter::formatCliSummary(report);

    std::string outJson = getOpt("--out-json");
    if (!outJson.empty()) {
        quantariat::BacktestReportWriter::writeFile(outJson, quantariat::BacktestReportWriter::toJson(report));
        std::cout << "Wrote JSON report: " << outJson << "\n";
    }
    std::string outHtml = getOpt("--out-html");
    if (!outHtml.empty()) {
        quantariat::BacktestReportWriter::writeFile(outHtml, quantariat::BacktestReportWriter::toHtml(report));
        std::cout << "Wrote HTML tearsheet: " << outHtml << "\n";
    }
    return 0;
}

}  // namespace

int main(int argc, char* argv[]) {
    try {
        CliArgs args = parseArgs(argc, argv);
        if (args.help || args.command.empty()) {
            printUsage();
            return args.help ? 0 : 1;
        }

        quantariat::Config cfg = quantariat::Config::loadDefault(args.configPath);
        if (!args.dataDirOverride.empty()) {
            cfg.dataDir = args.dataDirOverride;
        }
        if (!args.rscriptOverride.empty()) {
            cfg.rscriptPath = args.rscriptOverride;
        }

        quantariat::Logger logger(cfg.logsDir(), quantariat::Logger::parseLevel(cfg.logLevel));

        if (args.command == "status") {
            return runStatus(cfg, logger, args.json);
        }
        if (args.command == "scan") {
            return runScan(cfg, logger, args.tier);
        }
        if (args.command == "daemon") {
            return runDaemon(cfg, logger, argv[0]);
        }
        if (args.command == "llm-gate") {
            return runLlmGate(cfg, logger);
        }
        if (args.command == "news-refresh") {
            return runNewsRefresh(cfg, logger);
        }
        if (args.command == "options-refresh") {
            bool scheduled = std::find(args.extras.begin(), args.extras.end(), "--scheduled") != args.extras.end();
            return runOptionsRefresh(cfg, logger, scheduled);
        }
        if (args.command == "sync-broker") {
            return runSyncBroker(cfg, logger);
        }
        if (args.command == "publish") {
            bool dryRun = std::find(args.extras.begin(), args.extras.end(), "--dry-run") != args.extras.end();
            return runPublish(cfg, logger, dryRun);
        }
        if (args.command == "backtest") {
            return runBacktestCommand(cfg, logger, args.extras, args.tier);
        }

        std::cerr << "Unknown command: " << args.command << "\n\n";
        printUsage();
        return 1;
    } catch (const std::exception& ex) {
        std::cerr << "[ERROR] " << ex.what() << "\n";
        return 1;
    }
}
