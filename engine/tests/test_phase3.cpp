#include "algos/AlgoRegistry.hpp"
#include "algos/AlgoRunner.hpp"
#include "broker/PaperBroker.hpp"
#include "broker/PaperTradeExecutor.hpp"
#include "signal/SignalCombiner.hpp"
#include "core/Config.hpp"
#include "core/Json.hpp"
#include "core/Logger.hpp"
#include "core/SecretsStore.hpp"
#include "daemon/LocalApiServer.hpp"
#include "daemon/Scheduler.hpp"
#include "signal/RiskGuardrails.hpp"
#include "storage/Repositories.hpp"
#include "storage/SqliteDatabase.hpp"

#include <atomic>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#ifndef QUANTARIAT_ALGOS_DIR
#define QUANTARIAT_ALGOS_DIR "../algos"
#endif

namespace {

int gPassed = 0;
int gFailed = 0;

struct TestFailure : std::runtime_error {
    using std::runtime_error::runtime_error;
};

#define CHECK(expr)                                                                 \
    do {                                                                            \
        if (!(expr)) {                                                              \
            std::ostringstream _oss;                                                \
            _oss << __FILE__ << ":" << __LINE__ << " CHECK failed: " #expr;         \
            throw TestFailure(_oss.str());                                          \
        }                                                                           \
    } while (0)

#define CHECK_NEAR(a, b, eps)                                                       \
    do {                                                                            \
        double _va = (a);                                                           \
        double _vb = (b);                                                           \
        if (std::fabs(_va - _vb) > (eps)) {                                         \
            std::ostringstream _oss;                                                \
            _oss << __FILE__ << ":" << __LINE__ << " CHECK_NEAR failed: "           \
                 << _va << " vs " << _vb;                                           \
            throw TestFailure(_oss.str());                                          \
        }                                                                           \
    } while (0)

void runTest(const std::string& name, const std::function<void()>& fn) {
    try {
        fn();
        ++gPassed;
        std::cout << "[PASS] " << name << "\n";
    } catch (const std::exception& ex) {
        ++gFailed;
        std::cerr << "[FAIL] " << name << " — " << ex.what() << "\n";
    }
}

void testPaperBrokerBuyAndSell() {
    auto dir = std::filesystem::temp_directory_path() / "quantariat_test_p3_broker";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    quantariat::SqliteDatabase db((dir / "b.db").string());
    db.initSchema(5000.0, "paper");

    quantariat::UniverseRepo uRepo(db);
    uRepo.upsert({"AAPL", "NASDAQ", quantariat::TickerTier::Hot, 9e9, true, 100});

    quantariat::LedgerRepo lRepo(db);
    quantariat::PaperBroker broker(lRepo, 10.0, [](const std::string& t) {
        return quantariat::Quote{t, 100.0, 99.9, 100.1, 1000};
    });

    auto buyFill = broker.buy("AAPL", 500.0);
    CHECK(buyFill.side == "buy");
    CHECK(buyFill.isPaper);
    CHECK_NEAR(buyFill.price, 100.10, 1e-4);

    auto stateAfterBuy = lRepo.getState();
    CHECK_NEAR(stateAfterBuy.cashAvailable, 4500.0, 1e-2);
    auto open = lRepo.listOpenPositions();
    CHECK(open.size() == 1);

    auto sellFill = broker.sell("AAPL", open[0].qty);
    CHECK(sellFill.side == "sell");
    CHECK_NEAR(sellFill.price, 99.90, 1e-4);
    CHECK(lRepo.listOpenPositions().empty());
    CHECK(lRepo.listRecentTrades().size() == 2);

    std::filesystem::remove_all(dir, ec);
}

void testRiskGuardrailsSizingAndMaxHold() {
    quantariat::GuardrailConfig cfg;
    cfg.maxPctPerStock = 0.10;
    cfg.minOrderDollars = 250.0;
    cfg.maxHoldHours = 72;
    cfg.targetGkyzVol = 0.02;
    quantariat::RiskGuardrails g(cfg);

    // Calm stock gets full 10% cap ($500 on $5000)
    CHECK_NEAR(g.computePositionSize(5000.0, 5000.0, 0.01), 500.0, 1e-6);
    // Wild stock scales down closer to $250
    double wild = g.computePositionSize(5000.0, 5000.0, 0.08);
    CHECK(wild > 250.0 && wild < 350.0);
    // Cash below minOrderDollars -> skip
    CHECK_NEAR(g.computePositionSize(100.0, 5000.0, 0.02), 0.0, 1e-6);

    // Score-first ranking when cash is tight
    quantariat::LedgerState ledger{"paper", 600.0, 5000.0, 0, 0.0};
    quantariat::CombinedSignal s1{"LOW", 30.0, "BUY", 0.8, 0.02, 0, 0, 0, {}};
    quantariat::CombinedSignal s2{"HIGH", 80.0, "STRONG_BUY", 0.9, 0.02, 0, 0, 0, {}};
    auto orders = g.planEntries({s1, s2}, ledger, {});
    CHECK(orders.size() == 1);
    CHECK(orders[0].ticker == "HIGH");

    // Max-hold auto-exit
    quantariat::PositionRecord oldPos{1, "NVDA", "paper", 2.0, 100.0, 1000, 95.0, 110.0, "open"};
    auto exits = g.planMaxHoldExits({oldPos}, 1000 + 73 * 3600);
    CHECK(exits.size() == 1);
    CHECK(exits[0].reason == "max_hold");
    CHECK(g.planMaxHoldExits({oldPos}, 1000 + 10 * 3600).empty());
}

void testSchedulerAndLocalApiServer() {
    quantariat::Scheduler sched;
    sched.registerJob({"scan-t1", "scan", {"--tier=1"}, 300, true, 0, ""});
    auto due0 = sched.dueJobs(1000);
    CHECK(due0.size() == 1);
    sched.markRun("scan-t1", 1000);
    CHECK(sched.dueJobs(1100).empty());
    CHECK(sched.dueJobs(1301).size() == 1);

    auto dir = std::filesystem::temp_directory_path() / "quantariat_test_p3_api";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    quantariat::Config cfg;
    cfg.dataDir = dir.string();
    cfg.algosDir = QUANTARIAT_ALGOS_DIR;

    quantariat::SqliteDatabase db(cfg.databasePath());
    db.initSchema(5000.0, "paper");
    quantariat::SecretsStore secrets("com.quantariat.testapi");
    quantariat::Logger logger(cfg.logsDir());
    std::atomic<bool> paused{false};
    bool jobTriggered = false;

    quantariat::LocalApiServer api(
        cfg, db, secrets, logger, paused,
        [&](const std::string& jobId) {
            jobTriggered = (jobId == "scan-tier1");
            return jobTriggered;
        },
        nullptr,
        [](int pid) {
            return pid == 4242 ? std::string("Running LLM gate...\nApproved NVDA\n") : std::string();
        });

    auto logResp = api.handleRequest("GET", "/jobs/4242/log", "");
    CHECK(logResp.statusCode == 200);
    auto logJson = quantariat::JsonValue::parse(logResp.jsonBody);
    CHECK(logJson.at("output").asString().find("Approved NVDA") != std::string::npos);

    auto st = api.handleRequest("GET", "/status", "");
    CHECK(st.statusCode == 200);
    auto stJson = quantariat::JsonValue::parse(st.jsonBody);
    CHECK(stJson.at("running").asBool() == true);
    CHECK(stJson.at("paused").asBool() == false);

    auto pResp = api.handleRequest("POST", "/daemon/pause", "");
    CHECK(pResp.statusCode == 200);
    CHECK(paused.load() == true);

    auto rResp = api.handleRequest("POST", "/jobs/scan-tier1/run", "");
    CHECK(rResp.statusCode == 200);
    CHECK(jobTriggered);

    auto aResp = api.handleRequest("GET", "/algos", "");
    CHECK(aResp.statusCode == 200);
    CHECK(quantariat::JsonValue::parse(aResp.jsonBody).asArray().size() >= 5);

    // /evaluations/clear wipes cached evaluations and shortlist
    {
        quantariat::UniverseRepo uRepo(db);
        uRepo.upsert({"AAPL", "NASDAQ", quantariat::TickerTier::Hot, 1e9, true, 0});
        quantariat::EvalRepo eRepo(db);
        eRepo.insert("AAPL", 1000, "combined", 60.0, 0.9, "BUY", 0.8, 0.02, 5.0, 1.0, 0.7, "test");
        CHECK(quantariat::JsonValue::parse(api.handleRequest("GET", "/shortlist", "").jsonBody).asArray().size() == 1);
        auto clearEv = api.handleRequest("POST", "/evaluations/clear", "");
        CHECK(clearEv.statusCode == 200);
        CHECK(quantariat::JsonValue::parse(api.handleRequest("GET", "/shortlist", "").jsonBody).asArray().empty());
    }

    // /secrets/status NEVER exposes secret values
    auto secResp = api.handleRequest("GET", "/secrets/status", "");
    CHECK(secResp.statusCode == 200);
    auto secJson = quantariat::JsonValue::parse(secResp.jsonBody);
    std::string gemStatus = secJson.at("keys").at("GEMINI_API_KEY").asString();
    CHECK(gemStatus == "set" || gemStatus == "missing");

    // Reject unknown secret key
    auto badSec = api.handleRequest("POST", "/secrets", "{\"key\":\"BAD_KEY\",\"value\":\"x\"}");
    CHECK(badSec.statusCode == 400);

    // Daily ET scheduler test (16:30 EST)
    // 2026-12-28 15:30 UTC == 10:30 EST (not due)
    // 2026-12-28 21:35 UTC == 16:35 EST (due)
    // 2026-12-28 23:00 UTC == 18:00 EST (already ran today -> not due)
    // 2026-12-29 21:30 UTC == 16:30 EST next day (due again)
    auto makeUtc = [](int y, int mo, int d, int h, int mi) -> int64_t {
        std::tm tm{};
        tm.tm_year = y - 1900; tm.tm_mon = mo - 1; tm.tm_mday = d;
        tm.tm_hour = h; tm.tm_min = mi;
        return static_cast<int64_t>(timegm(&tm));
    };
    quantariat::Scheduler dailySched;
    dailySched.registerJob({"scan-tier3", "scan", {"--tier=3"}, 86400, true, 0, "16:30"});
    CHECK(dailySched.dueJobs(makeUtc(2026, 12, 28, 15, 30)).empty());
    CHECK(dailySched.dueJobs(makeUtc(2026, 12, 28, 21, 35)).size() == 1);
    dailySched.markRun("scan-tier3", makeUtc(2026, 12, 28, 21, 35));
    CHECK(dailySched.dueJobs(makeUtc(2026, 12, 28, 23, 0)).empty());
    CHECK(dailySched.dueJobs(makeUtc(2026, 12, 29, 21, 30)).size() == 1);

    // Active Operating Window checks (EST = UTC-5 in December)
    // Mon 2026-12-28 09:55 UTC == 04:55 EST (before 05:00 -> false)
    CHECK(!quantariat::Scheduler::isWithinActiveWindow(makeUtc(2026, 12, 28, 9, 55), "05:00", "19:00", true));
    // Mon 2026-12-28 10:00 UTC == 05:00 EST (start inclusive -> true)
    CHECK(quantariat::Scheduler::isWithinActiveWindow(makeUtc(2026, 12, 28, 10, 0), "05:00", "19:00", true));
    // Mon 2026-12-28 23:59 UTC == 18:59 EST (inside -> true)
    CHECK(quantariat::Scheduler::isWithinActiveWindow(makeUtc(2026, 12, 28, 23, 59), "05:00", "19:00", true));
    // Tue 2026-12-29 00:00 UTC == Mon 19:00 EST (end exclusive -> false)
    CHECK(!quantariat::Scheduler::isWithinActiveWindow(makeUtc(2026, 12, 29, 0, 0), "05:00", "19:00", true));
    // Sat 2026-12-26 17:00 UTC == 12:00 EST (weekend)
    CHECK(!quantariat::Scheduler::isWithinActiveWindow(makeUtc(2026, 12, 26, 17, 0), "05:00", "19:00", true));
    CHECK(quantariat::Scheduler::isWithinActiveWindow(makeUtc(2026, 12, 26, 17, 0), "05:00", "19:00", false));

    // /config/schedule GET & POST
    auto schedPost = api.handleRequest(
        "POST", "/config/schedule",
        R"({"active_window_enabled":true,"active_window_start_et":"06:00","active_window_end_et":"18:30","active_window_weekdays_only":false,"tier1_enabled":true,"tier1_interval_sec":600,"tier3_am_enabled":true,"tier3_am_et":"08:15","tier3_mid_enabled":true,"tier3_mid_et":"13:15","llm_interval_sec":1800})");
    CHECK(schedPost.statusCode == 200);
    auto schedGet = api.handleRequest("GET", "/config/schedule", "");
    CHECK(schedGet.statusCode == 200);
    auto schedJson = quantariat::JsonValue::parse(schedGet.jsonBody);
    CHECK(schedJson.at("active_window_start_et").asString() == "06:00");
    CHECK(schedJson.at("active_window_end_et").asString() == "18:30");
    CHECK(schedJson.at("active_window_weekdays_only").asBool() == false);
    CHECK(schedJson.contains("in_active_window"));
    CHECK(schedJson.at("tier1_interval_sec").asInt() == 600);
    CHECK(schedJson.at("tier3_am_et").asString() == "08:15");
    CHECK(schedJson.at("tier3_mid_et").asString() == "13:15");
    CHECK(schedJson.at("llm_interval_sec").asInt() == 1800);

    std::filesystem::remove_all(dir, ec);
}

void testAllFirstWaveRScripts() {
    auto algos = quantariat::AlgoRegistry::scanFolder(QUANTARIAT_ALGOS_DIR);
    CHECK(algos.size() >= 5);

    std::vector<quantariat::Candle> bars;
    for (int i = 0; i < 45; ++i) {
        double c = 100.0 + std::sin(i * 0.45) * 4.0;
        bars.push_back({1000 + i * 86400, c - 0.2, c + 1.0, c - 1.0, c, 150000.0});
    }

    quantariat::AlgoRunner runner("Rscript");
    for (const auto& algo : algos) {
        if (!algo.enabled) continue;
        auto res = runner.runBatch(algo, {{"AAPL", "1d", bars}});
        CHECK(res.size() == 1);
        CHECK(res[0].ticker == "AAPL");
        CHECK(res[0].score >= -100.0 && res[0].score <= 100.0);
        CHECK(res[0].confidence >= 0.0 && res[0].confidence <= 1.0);
    }
}

void testMinHoldPeriod() {
    quantariat::GuardrailConfig gcfg;
    gcfg.minHoldHours = 4;
    gcfg.maxHoldHours = 72;
    quantariat::RiskGuardrails guard(gcfg);

    quantariat::PositionRecord p;
    p.ticker = "NVDA";
    p.openedAt = 10000;
    p.status = "open";

    CHECK(!guard.meetsMinHold(p, 10000 + 3600));       // 1h < 4h -> blocked
    CHECK(guard.meetsMinHold(p, 10000 + 4 * 3600));    // 4h == 4h -> allowed

    quantariat::GuardrailConfig disabledCfg;
    disabledCfg.minHoldHours = 0;
    quantariat::RiskGuardrails disabledGuard(disabledCfg);
    CHECK(disabledGuard.meetsMinHold(p, 10000));       // 0h disables min hold
}

void testVolatilityFloorAndPositionCaps() {
    // 1. SignalCombiner min_gkyz_vol vetoes sleepy low-vol BUY -> HOLD
    quantariat::CombinerConfig ccfg;
    ccfg.minGkyzVol = 0.014;
    ccfg.buyEnterThreshold = 35.0;
    quantariat::SignalCombiner comb(ccfg);

    quantariat::AlgoResult sleepy;
    sleepy.ticker = "PFE";
    sleepy.algoId = "month_dip.R";
    sleepy.score = 65.0;
    sleepy.confidence = 0.9;
    sleepy.diagnostics["gkyz_vol"] = 0.008;
    auto resSleepy = comb.combine("PFE", {sleepy}, {{"month_dip.R", 1.0}});
    CHECK(resSleepy.verdict == "HOLD");

    quantariat::AlgoResult mover = sleepy;
    mover.ticker = "NVDA";
    mover.diagnostics["gkyz_vol"] = 0.025;
    auto resMover = comb.combine("NVDA", {mover}, {{"month_dip.R", 1.0}});
    CHECK(resMover.verdict == "BUY" || resMover.verdict == "STRONG_BUY");

    // 2. PaperTradeExecutor enforces min_gkyz_vol, max_open_positions, max_new_buys_per_day
    auto dir = std::filesystem::temp_directory_path() / "quantariat_test_p3_caps";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    quantariat::SqliteDatabase db((dir / "q.db").string());
    db.initSchema(5000.0, "paper");
    quantariat::UniverseRepo uRepo(db);
    uRepo.upsert({"PFE", "NYSE", quantariat::TickerTier::Hot, 1e8, true, 0});
    uRepo.upsert({"NVDA", "NASDAQ", quantariat::TickerTier::Hot, 1e9, true, 0});
    uRepo.upsert({"AMD", "NASDAQ", quantariat::TickerTier::Hot, 1e9, true, 0});

    quantariat::LedgerRepo lRepo(db);
    quantariat::PaperBroker broker(lRepo, 15.0, [](const std::string& t) {
        return quantariat::Quote{t, 100.0, 100.0, 100.0, 2000000};
    });
    quantariat::GuardrailConfig gcfg;
    gcfg.maxOpenPositions = 1;
    gcfg.maxNewBuysPerDay = 1;
    gcfg.minGkyzVol = 0.014;
    quantariat::RiskGuardrails guard(gcfg);

    quantariat::EvaluationRecord ePfe; ePfe.ticker = "PFE"; ePfe.gkyzVol = 0.008;
    quantariat::EvaluationRecord eNvda; eNvda.ticker = "NVDA"; eNvda.gkyzVol = 0.025;
    quantariat::EvaluationRecord eAmd; eAmd.ticker = "AMD"; eAmd.gkyzVol = 0.030;

    std::vector<quantariat::OrderProposal> props = {
        {"PFE", "buy", 400.0, "sleepy", {}},
        {"NVDA", "buy", 400.0, "mover1", {}},
        {"AMD", "buy", 400.0, "mover2", {}}
    };
    auto summary = quantariat::PaperTradeExecutor::execute(
        props, {ePfe, eNvda, eAmd}, lRepo, broker, guard, 2000000);
    CHECK(summary.buys == 1);      // PFE skipped (low vol), NVDA bought, AMD skipped (max_open_positions=1)
    CHECK(summary.skipped == 2);

    // 3. pruneOldEvaluations removes old rows while retaining latest per (ticker, algo_id)
    quantariat::EvalRepo eRepo(db);
    eRepo.insert("NVDA", 1000, "combined", 40.0, 0.8, "BUY", 1.0, 0.02, 5.0, 1.0, 0.8, "old");
    eRepo.insert("NVDA", 2000, "combined", 50.0, 0.8, "BUY", 1.0, 0.02, 5.0, 1.0, 0.8, "latest");
    int64_t pruned = db.pruneOldEvaluations(14);
    CHECK(pruned == 1);
    CHECK(db.countRows("evaluations") == 1);

    std::filesystem::remove_all(dir, ec);
}

}  // namespace

int main() {
    runTest("PaperBrokerBuyAndSell", testPaperBrokerBuyAndSell);
    runTest("RiskGuardrailsSizingAndMaxHold", testRiskGuardrailsSizingAndMaxHold);
    runTest("MinHoldPeriod", testMinHoldPeriod);
    runTest("VolatilityFloorAndPositionCaps", testVolatilityFloorAndPositionCaps);
    runTest("SchedulerAndLocalApiServer", testSchedulerAndLocalApiServer);
    runTest("AllFirstWaveRScripts", testAllFirstWaveRScripts);

    std::cout << "\nPhase 3 unit test summary: " << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
