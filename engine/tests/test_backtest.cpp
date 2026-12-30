#include "algos/AlgoRegistry.hpp"
#include "algos/AlgoRunner.hpp"
#include "backtest/BacktestDriver.hpp"
#include "backtest/BacktestEngine.hpp"
#include "backtest/BacktestMetrics.hpp"
#include "backtest/BacktestReportWriter.hpp"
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
#include <cstdlib>
#include <iostream>
#include <map>
#include <string>
#include <vector>

using namespace quantariat;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::cerr << "[FAIL] " << __FILE__ << ":" << __LINE__ << ": " #cond  \
                      << "\n";                                                   \
            std::exit(1);                                                        \
        }                                                                        \
    } while (0)

namespace {

bool approx(double a, double b, double eps = 1e-4) {
    return std::abs(a - b) <= eps;
}

std::vector<Candle> makeSyntheticBars(int days, double startPrice, double drift, int64_t startTs = 1704067200) {
    std::vector<Candle> bars;
    double px = startPrice;
    for (int i = 0; i < days; ++i) {
        Candle c;
        c.t = startTs + static_cast<int64_t>(i) * 86400LL;
        double wave = std::sin(static_cast<double>(i) * 0.35) * 0.025;
        double ret = drift + wave;
        c.o = px;
        c.c = px * (1.0 + ret);
        c.h = std::max(c.o, c.c) * 1.015;
        c.l = std::min(c.o, c.c) * 0.985;
        c.v = 1500000.0 + static_cast<double>((i % 7) * 100000);
        bars.push_back(c);
        px = c.c;
    }
    return bars;
}

void testStopTargetTieBreak() {
    auto bars = makeSyntheticBars(10, 100.0, 0.0);
    // Day 2: both stop (95) and target (107) hit intraday.
    bars[2].o = 100.0;
    bars[2].h = 110.0;
    bars[2].l = 90.0;
    bars[2].c = 101.0;

    auto data = BacktestDriver::buildBarMapFromMemory({{"TEST", bars}}, bars, {}, 1.0);
    SignalTensor tensor;
    AlgoMeta meta;
    meta.id = "synth.R";
    meta.name = "Synthetic";
    meta.weight = 1.0;
    meta.enabled = true;
    tensor.algos = {meta};

    AlgoResult buySig;
    buySig.algoId = "synth.R";
    buySig.ticker = "TEST";
    buySig.score = 80.0;
    buySig.confidence = 0.9;
    buySig.side = "long";
    buySig.stop = 95.0;
    buySig.target = 107.0;
    buySig.diagnostics["gkyz_vol"] = 0.02;
    tensor.byDateTicker[bars[0].t]["TEST"] = {buySig};
    for (const auto& b : bars) tensor.dates.push_back(b.t);

    BacktestConfig cfg;
    cfg.startingCash = 10000.0;
    cfg.slippageBps = 0.0;
    cfg.smallCapSlippageBps = 0.0;
    cfg.fillMode = FillMode::NextOpen;
    cfg.tieBreak = TieBreakMode::StopFirst;
    cfg.guardrails.maxPctPerStock = 0.50;
    cfg.guardrails.minOrderDollars = 100.0;
    cfg.combiner.buyEnterThreshold = 20.0;

    auto stopRes = BacktestEngine::run(data, tensor, cfg);
    CHECK(!stopRes.trades.empty());
    CHECK(stopRes.trades.front().exitReason == "stop");
    CHECK(stopRes.metrics.netProfitDollars < 0.0);

    cfg.tieBreak = TieBreakMode::TargetFirst;
    auto targetRes = BacktestEngine::run(data, tensor, cfg);
    CHECK(!targetRes.trades.empty());
    CHECK(targetRes.trades.front().exitReason == "target");
    CHECK(targetRes.metrics.netProfitDollars > 0.0);
    std::cout << "[PASS] testStopTargetTieBreak\n";
}

void testWholeSharesAndCapsAndFx() {
    auto usBars = makeSyntheticBars(8, 300.0, 0.01);
    auto caBars = makeSyntheticBars(8, 50.0, 0.01);
    std::vector<Candle> fxBars;
    for (const auto& b : usBars) {
        fxBars.push_back({b.t, 1.40, 1.40, 1.40, 1.40, 0.0});
    }

    auto data = BacktestDriver::buildBarMapFromMemory(
        {{"AAPL", usBars}, {"SHOP.TO", caBars}}, usBars, fxBars, 1.40);

    SignalTensor tensor;
    AlgoMeta meta{"synth.R", "Synthetic", "", "1d", 1.0, true};
    tensor.algos = {meta};
    for (const auto& b : usBars) tensor.dates.push_back(b.t);

    AlgoResult a{"synth.R", "AAPL", 85.0, 0.9, "long", 250.0, 380.0, {{"gkyz_vol", 0.02}}, ""};
    AlgoResult s{"synth.R", "SHOP.TO", 80.0, 0.9, "long", 40.0, 70.0, {{"gkyz_vol", 0.02}}, ""};
    tensor.byDateTicker[usBars[0].t]["AAPL"] = {a};
    tensor.byDateTicker[usBars[0].t]["SHOP.TO"] = {s};

    BacktestConfig cfg;
    cfg.startingCash = 5000.0;
    cfg.wholeShares = true;
    cfg.slippageBps = 0.0;
    cfg.smallCapSlippageBps = 0.0;
    cfg.guardrails.maxPctPerStock = 0.25;  // $1,250 CAD max
    cfg.guardrails.minOrderDollars = 100.0;
    cfg.guardrails.maxOpenPositions = 1;
    cfg.guardrails.maxNewBuysPerDay = 1;
    cfg.combiner.buyEnterThreshold = 20.0;

    auto res = BacktestEngine::run(data, tensor, cfg);
    CHECK(res.trades.size() == 1);
    const auto& tr = res.trades.front();
    CHECK(tr.ticker == "AAPL");
    // Qty must be integer whole shares in whole-share mode.
    CHECK(approx(tr.qty, std::floor(tr.qty), 1e-9));
    // FX should be 1.40 for US ticker.
    CHECK(approx(tr.entryFx, 1.40, 1e-6));
    CHECK(!res.capitalScenarios.empty());
    std::cout << "[PASS] testWholeSharesAndCapsAndFx\n";
}

void testMetricsAndSpearmanAndReport() {
    std::vector<double> x{1, 2, 3, 4, 5};
    std::vector<double> y{10, 20, 30, 40, 50};
    CHECK(approx(BacktestMetrics::spearmanCorrelation(x, y), 1.0, 1e-9));

    std::vector<double> yRev{50, 40, 30, 20, 10};
    CHECK(approx(BacktestMetrics::spearmanCorrelation(x, yRev), -1.0, 1e-9));

    auto bars = makeSyntheticBars(6, 100.0, 0.02);
    auto data = BacktestDriver::buildBarMapFromMemory({{"AAA", bars}}, bars, {}, 1.38);
    SignalTensor tensor;
    tensor.algos = {{"synth.R", "Synthetic", "", "1d", 1.0, true}};
    for (const auto& b : bars) tensor.dates.push_back(b.t);
    AlgoResult buy{"synth.R", "AAA", 75.0, 0.9, "long", 85.0, 130.0, {{"gkyz_vol", 0.02}}, ""};
    tensor.byDateTicker[bars[0].t]["AAA"] = {buy};

    BacktestConfig cfg;
    cfg.startingCash = 5000.0;
    cfg.slippageBps = 15.0;
    cfg.guardrails.maxPctPerStock = 0.50;
    cfg.combiner.buyEnterThreshold = 20.0;

    auto report = BacktestEngine::runFullReport(data, tensor, cfg);
    const auto& m = report.primary.metrics;
    CHECK(approx(m.grossProfitDollars - m.totalSlippageFees, m.netProfitDollars, 1e-2));
    CHECK(report.primary.capitalScenarios.size() == 5);

    std::string cli = BacktestReportWriter::formatCliSummary(report);
    CHECK(cli.find("ESTIMATED PROFIT") != std::string::npos);
    CHECK(cli.find("WHAT-IF PROFIT BY STARTING CAPITAL") != std::string::npos);

    std::string json = BacktestReportWriter::toJson(report);
    CHECK(json.find("\"net_profit_cad\"") != std::string::npos);
    CHECK(json.find("\"capital_scenarios\"") != std::string::npos);

    std::string html = BacktestReportWriter::toHtml(report);
    CHECK(html.find("Estimated Net Profit") != std::string::npos);
    CHECK(html.find("<svg") != std::string::npos);
    std::cout << "[PASS] testMetricsAndSpearmanAndReport\n";
}

void testRDriverParityAndZeroLookAhead() {
    auto aapl = makeSyntheticBars(70, 150.0, -0.002);
    auto msft = makeSyntheticBars(70, 300.0, 0.003);
    // Create a variant where the last 10 bars are wildly mutated.
    auto aaplFut = aapl;
    auto msftFut = msft;
    for (size_t i = 60; i < 70; ++i) {
        aaplFut[i].c *= 3.0;
        aaplFut[i].h *= 3.1;
        aaplFut[i].l *= 2.9;
        msftFut[i].c *= 0.4;
        msftFut[i].h *= 0.45;
        msftFut[i].l *= 0.35;
    }

    auto algos = AlgoRegistry::scanFolder(QUANTARIAT_ALGOS_DIR);
    AlgoMeta testAlgo;
    for (const auto& a : algos) {
        if (a.id == "cs_short_reversal.R") {
            testAlgo = a;
            break;
        }
    }
    CHECK(!testAlgo.id.empty());

    auto dataOrig = BacktestDriver::buildBarMapFromMemory({{"AAPL", aapl}, {"MSFT", msft}});
    auto dataMut = BacktestDriver::buildBarMapFromMemory({{"AAPL", aaplFut}, {"MSFT", msftFut}});

    BacktestConfig cfg;
    cfg.algosDir = QUANTARIAT_ALGOS_DIR;
    cfg.fromUnix = aapl[55].t;
    cfg.toUnix = aapl[59].t;
    cfg.windowBars = 120;
    cfg.useCache = false;

    auto tOrig = BacktestDriver::runAlgos(dataOrig, {testAlgo}, cfg);
    auto tMut = BacktestDriver::runAlgos(dataMut, {testAlgo}, cfg);

    // Zero look-ahead: scores at day 59 must be identical even after mutating days 60..69.
    const int64_t checkDate = aapl[59].t;
    CHECK(tOrig.byDateTicker.count(checkDate) == 1);
    CHECK(tMut.byDateTicker.count(checkDate) == 1);
    for (const std::string& tk : {"AAPL", "MSFT"}) {
        double s1 = tOrig.byDateTicker[checkDate][tk].front().score;
        double s2 = tMut.byDateTicker[checkDate][tk].front().score;
        CHECK(approx(s1, s2, 1e-6));
    }

    // Live parity check against AlgoRunner::runBatch on day 59.
    AlgoRunner runner("Rscript");
    std::vector<AlgoBatchItem> batch;
    batch.push_back({"AAPL", "1d", std::vector<Candle>(aapl.begin(), aapl.begin() + 60)});
    batch.push_back({"MSFT", "1d", std::vector<Candle>(msft.begin(), msft.begin() + 60)});
    auto liveResults = runner.runBatch(testAlgo, batch);
    for (const auto& lr : liveResults) {
        double btScore = tOrig.byDateTicker[checkDate][lr.ticker].front().score;
        CHECK(approx(btScore, lr.score, 1e-2));
    }
    std::cout << "[PASS] testRDriverParityAndZeroLookAhead\n";
}

void testBacktestLocalApiEndpoints() {
    auto dir = std::filesystem::temp_directory_path() / "quantariat_test_bt_api";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    auto outDir = dir / "reports";

    Config cfg;
    cfg.dataDir = dir.string();
    cfg.algosDir = QUANTARIAT_ALGOS_DIR;
    SqliteDatabase db(cfg.databasePath());
    db.initSchema(10000.0, "paper");
    SecretsStore secrets("com.quantariat.testbtapi");
    Logger logger(cfg.logsDir());
    std::atomic<bool> paused{false};

    std::vector<std::string> capturedArgs;
    std::string capturedSummary;
    LocalApiServer api(
        cfg, db, secrets, logger, paused, nullptr, nullptr, nullptr,
        [&](const std::vector<std::string>& args, const std::string& summary, std::string*) -> int {
            capturedArgs = args;
            capturedSummary = summary;
            JobRepo jRepo(db);
            int64_t rowId = jRepo.startJob("backtest", 7777, 1000, summary);
            jRepo.finishJob(rowId, 1010, 0, "ok", "Completed backtest");
            return 7777;
        });

    // Before any run: /backtest/latest returns has_report=false
    auto emptyLatest = api.handleRequest("GET", "/backtest/latest", "");
    CHECK(emptyLatest.statusCode == 200);
    auto emptyJson = JsonValue::parse(emptyLatest.jsonBody);
    CHECK(emptyJson.at("ok").asBool() == true);
    CHECK(emptyJson.at("has_report").asBool() == false);

    // POST /backtest/run spawns with --tier=all, --algos-dir, --out-html, --out-json
    std::string reqBody =
        "{\"from\":\"2025-12-29\",\"to\":\"2026-12-29\",\"universe\":\"all\","
        "\"starting_cash\":10000,\"whole_shares\":true,\"fill_mode\":\"open\","
        "\"slippage_bps\":15,\"backfill\":false,\"ablate\":true,\"walk_forward\":true,"
        "\"output_dir\":\"" + JsonValue::escapeString(outDir.string()) + "\"}";
    auto runResp = api.handleRequest("POST", "/backtest/run", reqBody);
    CHECK(runResp.statusCode == 200);
    auto runJson = JsonValue::parse(runResp.jsonBody);
    CHECK(runJson.at("ok").asBool() == true);
    CHECK(runJson.at("pid").asInt() == 7777);
    const std::string htmlPath = runJson.at("html_path").asString();
    const std::string jsonPath = runJson.at("json_path").asString();
    CHECK(htmlPath.find(outDir.string()) == 0);
    CHECK(jsonPath.find(outDir.string()) == 0);

    auto hasArg = [&](const std::string& a) {
        return std::find(capturedArgs.begin(), capturedArgs.end(), a) != capturedArgs.end();
    };
    CHECK(hasArg("--tier=all"));
    CHECK(hasArg("--whole-shares"));
    CHECK(hasArg("--ablate"));
    CHECK(hasArg("--walk-forward"));
    CHECK(hasArg("--algos-dir"));
    CHECK(hasArg(QUANTARIAT_ALGOS_DIR));

    // Write a synthetic BacktestReport JSON & HTML to verify /backtest/latest summary extraction
    BacktestReport rep;
    rep.fromDate = "2025-12-29";
    rep.toDate = "2026-12-29";
    rep.tickerCount = 42;
    rep.primary.metrics.startingEquity = 10000.0;
    rep.primary.metrics.endingEquity = 11756.89;
    rep.primary.metrics.netProfitDollars = 1756.89;
    rep.primary.metrics.totalReturn = 0.1757;
    rep.primary.metrics.sharpe = 1.23;
    rep.primary.metrics.endingFxUsdCad = 1.40;
    rep.hasWalkForward = true;
    rep.walkForwardOosMetrics.netProfitDollars = 937.02;
    rep.walkForwardOosMetrics.sharpe = 1.16;
    BacktestReportWriter::writeFile(jsonPath, BacktestReportWriter::toJson(rep));
    BacktestReportWriter::writeFile(htmlPath, BacktestReportWriter::toHtml(rep));

    auto latestResp = api.handleRequest("GET", "/backtest/latest", "");
    CHECK(latestResp.statusCode == 200);
    auto latestJson = JsonValue::parse(latestResp.jsonBody);
    CHECK(latestJson.at("has_report").asBool() == true);
    CHECK(latestJson.at("status").asString() == "ok");
    CHECK(latestJson.at("html_exists").asBool() == true);
    CHECK(latestJson.at("json_exists").asBool() == true);
    CHECK(approx(latestJson.at("portfolio").at("net_profit_cad").asDouble(), 1756.89, 1e-2));
    CHECK(approx(latestJson.at("walk_forward").at("stitched_oos").at("sharpe").asDouble(), 1.16, 1e-2));
    // Heavy arrays omitted from lightweight socket summary
    CHECK(!latestJson.contains("equity_curve"));
    CHECK(!latestJson.contains("trades"));

    std::filesystem::remove_all(dir, ec);
    std::cout << "[PASS] testBacktestLocalApiEndpoints\n";
}

}  // namespace

int main() {
    testStopTargetTieBreak();
    testWholeSharesAndCapsAndFx();
    testMetricsAndSpearmanAndReport();
    testRDriverParityAndZeroLookAhead();
    testBacktestLocalApiEndpoints();
    std::cout << "All backtest unit tests PASSED.\n";
    return 0;
}
