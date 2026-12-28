#include "algos/AlgoRegistry.hpp"
#include "core/Config.hpp"
#include "core/Json.hpp"
#include "core/Logger.hpp"
#include "core/SecretsStore.hpp"
#include "daemon/LocalApiServer.hpp"
#include "storage/Repositories.hpp"
#include "storage/SqliteDatabase.hpp"

#include <atomic>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>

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

void testUniverseEndpoints() {
    auto dir = std::filesystem::temp_directory_path() / "quantariat_test_p45_universe";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    quantariat::Config cfg;
    cfg.dataDir = dir.string();
    quantariat::SqliteDatabase db(cfg.databasePath());
    db.initSchema(5000.0, "paper");
    quantariat::SecretsStore secrets("com.quantariat.testp45");
    quantariat::Logger logger(cfg.logsDir());
    std::atomic<bool> paused{false};
    quantariat::LocalApiServer api(cfg, db, secrets, logger, paused);

    auto addResp = api.handleRequest("POST", "/universe",
                                     "{\"tickers\":\"PLTR, su.to\",\"tier\":\"warm\"}");
    CHECK(addResp.statusCode == 200);
    auto list0 = quantariat::JsonValue::parse(api.handleRequest("GET", "/universe", "").jsonBody);
    CHECK(list0.asArray().size() == 2);

    auto delResp = api.handleRequest("DELETE", "/universe/PLTR", "");
    CHECK(delResp.statusCode == 200);
    auto list1 = quantariat::JsonValue::parse(api.handleRequest("GET", "/universe", "").jsonBody);
    CHECK(list1.asArray().size() == 1);
    CHECK(list1.asArray()[0].at("ticker").asString() == "SU.TO");
    CHECK(list1.asArray()[0].at("exchange").asString() == "TSX");

    auto refResp = api.handleRequest("POST", "/universe/refresh", "");
    CHECK(refResp.statusCode == 200);
    auto list2 = quantariat::JsonValue::parse(api.handleRequest("GET", "/universe", "").jsonBody);
    CHECK(list2.asArray().size() >= 18);

    // Import CSV with merge
    auto mergeResp = api.handleRequest(
        "POST", "/universe/import",
        "{\"mode\":\"merge\",\"csv\":\"ticker,exchange,tier,avg_dollar_vol\\nSOFI,NASDAQ,hot,50000000\\n\"}");
    CHECK(mergeResp.statusCode == 200);
    auto listMerge = quantariat::JsonValue::parse(api.handleRequest("GET", "/universe", "").jsonBody);
    CHECK(listMerge.asArray().size() == list2.asArray().size() + 1);

    // Import CSV with overwrite replaces active set cleanly
    auto owResp = api.handleRequest(
        "POST", "/universe/import",
        "{\"mode\":\"overwrite\",\"csv\":\"ticker,exchange,tier,avg_dollar_vol\\nIBM,NYSE,warm,100000000\\nBNS.TO,TSX,cold,80000000\\n\"}");
    CHECK(owResp.statusCode == 200);
    auto listOw = quantariat::JsonValue::parse(api.handleRequest("GET", "/universe", "").jsonBody);
    CHECK(listOw.asArray().size() == 2);

    // Preset switch: full & limited
    auto fullResp = api.handleRequest("POST", "/universe/preset", "{\"preset\":\"full\"}");
    CHECK(fullResp.statusCode == 200);
    auto badPreset = api.handleRequest("POST", "/universe/preset", "{\"preset\":\"invalid\"}");
    CHECK(badPreset.statusCode == 400);

    std::filesystem::remove_all(dir, ec);
}

void testPaperCashAdjustResetAndLiveGuard() {
    auto dir = std::filesystem::temp_directory_path() / "quantariat_test_p45_paper";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    quantariat::Config cfg;
    cfg.dataDir = dir.string();
    quantariat::SqliteDatabase db(cfg.databasePath());
    db.initSchema(5000.0, "paper");
    quantariat::SecretsStore secrets("com.quantariat.testp45");
    quantariat::Logger logger(cfg.logsDir());
    std::atomic<bool> paused{false};
    quantariat::LocalApiServer api(cfg, db, secrets, logger, paused);

    // Deposit +2500
    auto dep = api.handleRequest("POST", "/ledger/paper/adjust", "{\"delta\":2500}");
    CHECK(dep.statusCode == 200);
    auto depJson = quantariat::JsonValue::parse(dep.jsonBody);
    CHECK_NEAR(depJson.at("cash_available").asDouble(), 7500.0, 1e-6);

    // Reject over-withdrawal
    auto badWd = api.handleRequest("POST", "/ledger/paper/adjust", "{\"delta\":-9000}");
    CHECK(badWd.statusCode == 400);

    // Reset to 10000
    auto rst = api.handleRequest("POST", "/ledger/paper/reset", "{\"starting_cash\":10000}");
    CHECK(rst.statusCode == 200);
    CHECK_NEAR(quantariat::JsonValue::parse(rst.jsonBody).at("cash_available").asDouble(), 10000.0, 1e-6);

    // Reject paper mutations when active_mode != "paper"
    quantariat::LedgerRepo lRepo(db);
    auto s = lRepo.getState();
    s.activeMode = "ibkr";
    lRepo.updateState(s);
    CHECK(api.handleRequest("POST", "/ledger/paper/adjust", "{\"delta\":100}").statusCode == 400);
    CHECK(api.handleRequest("POST", "/ledger/paper/reset", "{\"starting_cash\":5000}").statusCode == 400);

    std::filesystem::remove_all(dir, ec);
}

void testRiskConfigAndAlgoMetadataUpdate() {
    auto dir = std::filesystem::temp_directory_path() / "quantariat_test_p45_risk";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir / "algos", ec);
    auto algoFile = dir / "algos" / "sample.R";
    {
        std::ofstream out(algoFile);
        out << "# @name: Sample Algo\n"
            << "# @horizon: 1d\n"
            << "# @weight: 1.00\n"
            << "# @enabled: true\n";
    }

    quantariat::Config cfg;
    cfg.dataDir = dir.string();
    cfg.algosDir = (dir / "algos").string();
    quantariat::SqliteDatabase db(cfg.databasePath());
    db.initSchema(5000.0, "paper");
    quantariat::SecretsStore secrets("com.quantariat.testp45");
    quantariat::Logger logger(cfg.logsDir());
    std::atomic<bool> paused{false};
    quantariat::LocalApiServer api(cfg, db, secrets, logger, paused);

    auto rResp = api.handleRequest(
        "POST", "/config/risk",
        "{\"max_pct_per_stock\":0.15,\"min_order_dollars\":350,\"max_hold_hours\":48,\"paper_slippage_bps\":20,\"include_tsx\":false}");
    CHECK(rResp.statusCode == 200);
    CHECK_NEAR(cfg.maxPctPerStock, 0.15, 1e-6);
    CHECK_NEAR(cfg.minOrderDollars, 350.0, 1e-6);
    CHECK(cfg.maxHoldHours == 48);
    CHECK(cfg.includeTsx == false);
    CHECK(std::filesystem::exists(dir / "risk_config.json"));

    auto aResp = api.handleRequest("POST", "/algos/sample.R", "{\"enabled\":false,\"weight\":0.5}");
    CHECK(aResp.statusCode == 200);
    auto meta = quantariat::AlgoRegistry::parseMetadata(algoFile.string());
    CHECK(meta.enabled == false);
    CHECK_NEAR(meta.weight, 0.5, 1e-6);

    auto pResp = api.handleRequest(
        "POST", "/config/publish",
        "{\"publish_enabled\":true,\"git_repo_path\":\"/tmp/site\",\"publish_subfolder\":\"quantariat\"}");
    CHECK(pResp.statusCode == 200);
    CHECK(cfg.publishEnabled == true);
    CHECK(cfg.gitRepoPath == "/tmp/site");
    CHECK(cfg.publishSubfolder == "quantariat");
    CHECK(std::filesystem::exists(dir / "publish_config.json"));

    std::filesystem::remove_all(dir, ec);
}

void testShortlistDedupeAndJobSummaries() {
    auto dir = std::filesystem::temp_directory_path() / "quantariat_test_p45_shortlist";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    quantariat::SqliteDatabase db((dir / "s.db").string());
    db.initSchema(5000.0, "paper");

    quantariat::UniverseRepo uRepo(db);
    uRepo.upsert({"NVDA", "NASDAQ", quantariat::TickerTier::Hot, 1e10, true, 100});
    uRepo.upsert({"AAPL", "NASDAQ", quantariat::TickerTier::Hot, 9e9, true, 100});

    quantariat::EvalRepo eRepo(db);
    // Older lower NVDA score, newer higher NVDA score, and middle AAPL score
    eRepo.insert("NVDA", 100, "combined", 10.0, 0.5, "HOLD", 0.5, 0.02, 5.0, 1.0, 0.8, "old");
    eRepo.insert("AAPL", 150, "combined", -15.0, 0.6, "HOLD", 0.7, 0.015, 7.0, 1.1, 0.85, "gkyz=1.5%");
    eRepo.insert("NVDA", 200, "combined", 67.2, 0.9, "STRONG_BUY", 1.0, 0.025, 4.0, 0.9, 0.72, "gkyz=2.5%");

    auto list = eRepo.listLatestCombined(10);
    CHECK(list.size() == 2);
    CHECK(list[0].ticker == "NVDA");
    CHECK_NEAR(list[0].score, 67.2, 1e-4);
    CHECK(list[0].note == "gkyz=2.5%");
    CHECK(list[1].ticker == "AAPL");

    quantariat::JobRepo jRepo(db);
    int64_t jid = jRepo.startJob("scan-tier1", 1234, 1000, "Analyzing 2 tickers: NVDA, AAPL");
    auto running = jRepo.listRecent(5);
    CHECK(running.size() == 1);
    CHECK(running[0].summary.find("NVDA, AAPL") != std::string::npos);

    jRepo.finishJob(jid, 1005, 0, "ok", "Completed — 2 tickers: NVDA, AAPL");
    auto done = jRepo.listRecent(5);
    CHECK(done[0].status == "ok");
    CHECK(done[0].summary.find("Completed") != std::string::npos);

    std::filesystem::remove_all(dir, ec);
}

}  // namespace

int main() {
    runTest("UniverseEndpoints", testUniverseEndpoints);
    runTest("PaperCashAdjustResetAndLiveGuard", testPaperCashAdjustResetAndLiveGuard);
    runTest("RiskConfigAndAlgoMetadataUpdate", testRiskConfigAndAlgoMetadataUpdate);
    runTest("ShortlistDedupeAndJobSummaries", testShortlistDedupeAndJobSummaries);

    std::cout << "\nPhase 4.5 unit test summary: " << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
