#include "algos/AlgoRegistry.hpp"
#include "algos/AlgoRunner.hpp"
#include "core/Json.hpp"
#include "data/NewsSources.hpp"
#include "data/UniverseManager.hpp"
#include "data/YahooSource.hpp"
#include "signal/SignalCombiner.hpp"
#include "storage/Repositories.hpp"
#include "storage/SqliteDatabase.hpp"

#include <cmath>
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

void testJsonRoundTrip() {
    auto parsed = quantariat::JsonValue::parse(
        "{\"a\":1,\"b\":true,\"c\":null,\"d\":\"hi\\n\\\"you\\\"\",\"e\":[1,2,3]}");
    CHECK(parsed.isObject());
    CHECK_NEAR(parsed.at("a").asDouble(), 1.0, 1e-9);
    CHECK(parsed.at("b").asBool() == true);
    CHECK(parsed.at("c").isNull());
    CHECK(parsed.at("d").asString() == "hi\n\"you\"");
    CHECK(parsed.at("e").asArray().size() == 3);

    auto dumped = parsed.dump(false);
    auto reparsed = quantariat::JsonValue::parse(dumped);
    CHECK(reparsed.at("d").asString() == "hi\n\"you\"");
}

void testYahooChartAndScreenerParsing() {
    const std::string chartJson = R"JSON({
      "chart": {
        "result": [{
          "timestamp": [1000, 2000, 3000],
          "indicators": {
            "quote": [{
              "open": [10.0, null, 12.0],
              "high": [11.0, null, 13.0],
              "low":  [9.5,  null, 11.5],
              "close":[10.5, null, 12.5],
              "volume":[1000, null, 2000]
            }]
          }
        }]
      }
    })JSON";

    auto bars = quantariat::YahooSource::parseChartJson(chartJson, 0);
    CHECK(bars.size() == 2);
    CHECK(bars[0].t == 1000);
    CHECK_NEAR(bars[0].c, 10.5, 1e-9);
    CHECK(bars[1].t == 3000);
    CHECK_NEAR(bars[1].v, 2000.0, 1e-9);

    auto filtered = quantariat::YahooSource::parseChartJson(chartJson, 2500);
    CHECK(filtered.size() == 1);
    CHECK(filtered[0].t == 3000);

    // Retry behavior with mocked HTTP getter
    int calls = 0;
    quantariat::YahooSource mockYahoo(1000.0, 3, [&](const std::string&) {
        ++calls;
        if (calls == 1) return quantariat::HttpResponse{429, "", ""};
        return quantariat::HttpResponse{200, chartJson, ""};
    });
    auto retryBars = mockYahoo.fetchBars("AAPL", "1d", 0);
    CHECK(calls == 2);
    CHECK(retryBars.size() == 2);

    const std::string scrJson =
        R"JSON({"finance":{"result":[{"quotes":[{"symbol":"NVDA"},{"symbol":"AMD"}]}]}})JSON";
    auto movers = quantariat::YahooSource::parseScreenerJson(scrJson);
    CHECK(movers.size() == 2);
    CHECK(movers[0] == "NVDA");
}

void testNewsParsing() {
    const std::string yahooNews = R"JSON({
      "news": [
        {"title":"AAPL beats earnings","link":"https://example.com/1","providerPublishTime":2000},
        {"title":"Old news","link":"https://example.com/2","providerPublishTime":500}
      ]
    })JSON";
    auto items = quantariat::YahooNewsSource::parseSearchNewsJson("AAPL", yahooNews, 1000, 2500);
    CHECK(items.size() == 1);
    CHECK(items[0].title == "AAPL beats earnings");
    CHECK(items[0].fetchedAt == 2500);

    const std::string rssXml =
        "<rss><channel>"
        "<item><title><![CDATA[SHOP.TO expands platform]]></title><link>https://a/1</link></item>"
        "<item><title>Unrelated headline</title><link>https://a/2</link></item>"
        "</channel></rss>";
    auto rssItems = quantariat::RssNewsSource::parseRssXml(rssXml, "SHOP.TO", 3000);
    CHECK(rssItems.size() == 1);
    CHECK(rssItems[0].source == "rss");
    CHECK(rssItems[0].url == "https://a/1");
}

void testUniverseManagerAndRepos() {
    quantariat::Config cfg;
    cfg.minPrice = 5.0;
    cfg.minAvgDollarVol = 10000000.0;
    cfg.includeTsx = true;
    quantariat::UniverseManager mgr(cfg);

    CHECK(mgr.isTradable("AAPL", 180.0, 5e9));
    CHECK(!mgr.isTradable("PENNY", 2.0, 5e7));
    CHECK(!mgr.isTradable("WARR-W", 10.0, 5e7));
    CHECK(mgr.isTradable("SHOP.TO", 100.0, 5e7));

    auto seed = quantariat::UniverseManager::seedBaselineUniverse(true);
    auto tiered = mgr.assignTiers(seed, {"JPM"}, {"ENB.TO"});
    bool jpmHot = false;
    bool enbHot = false;
    for (const auto& e : tiered) {
        if (e.ticker == "JPM" && e.tier == quantariat::TickerTier::Hot) jpmHot = true;
        if (e.ticker == "ENB.TO" && e.tier == quantariat::TickerTier::Hot) enbHot = true;
    }
    CHECK(jpmHot);
    CHECK(enbHot);

    auto dir = std::filesystem::temp_directory_path() / "quantariat_test_p2_repos";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    quantariat::SqliteDatabase db((dir / "p2.db").string());
    db.initSchema(5000.0, "paper");

    quantariat::UniverseRepo uRepo(db);
    uRepo.upsert({"AAPL", "NASDAQ", quantariat::TickerTier::Hot, 9e9, true, 100});
    CHECK(uRepo.listByTier(quantariat::TickerTier::Hot).size() == 1);

    quantariat::BarRepo bRepo(db);
    bRepo.upsertBatch("AAPL", "1d", {{100, 10, 11, 9, 10.5, 1000}, {200, 10.5, 12, 10, 11.5, 1200}});
    auto recent = bRepo.getRecent("AAPL", "1d", 10);
    CHECK(recent.size() == 2);
    CHECK(recent[0].t == 100);
    CHECK(recent[1].t == 200);

    quantariat::NewsRepo nRepo(db);
    nRepo.insertIgnore({"AAPL", "yahoo", "Title", "https://dup/1", 100, 101});
    nRepo.insertIgnore({"AAPL", "yahoo", "Title", "https://dup/1", 100, 102});
    CHECK(nRepo.listRecent("AAPL").size() == 1);

    std::filesystem::remove_all(dir, ec);
}

void testAlgoRegistryAndMonthDipR() {
    auto algos = quantariat::AlgoRegistry::scanFolder(QUANTARIAT_ALGOS_DIR);
    CHECK(!algos.empty());
    // Ensure _json_io.R and _template.R are skipped
    for (const auto& a : algos) {
        CHECK(a.id.front() != '_');
    }

    auto it = std::find_if(algos.begin(), algos.end(),
                           [](const quantariat::AlgoMeta& a) { return a.id == "month_dip.R"; });
    CHECK(it != algos.end());
    CHECK(it->enabled == true);

    // Build 30 bars with an ~8% pullback and mild bounce on final bar
    std::vector<quantariat::Candle> bars;
    for (int i = 0; i < 30; ++i) {
        double close = (i < 20) ? 100.0 : (i < 29 ? 91.5 : 92.5);
        bars.push_back({1000 + i * 86400, close, close + 1.0, close - 1.0, close, 100000.0});
    }

    quantariat::AlgoRunner runner("Rscript");
    auto results = runner.runBatch(*it, {{"TEST", "1d", bars}});
    CHECK(results.size() == 1);
    CHECK(results[0].ticker == "TEST");
    CHECK(results[0].score > 20.0);
    CHECK(results[0].side == "long");
}

void testSignalCombinerVetoesAndHysteresis() {
    quantariat::CombinerConfig cfg;
    cfg.consensusMinPct = 0.45;
    cfg.amihudVetoThreshold = 3.0;
    quantariat::SignalCombiner combiner(cfg);

    // Strong bullish consensus
    std::vector<quantariat::AlgoResult> bull = {
        {"a1", "NVDA", 70.0, 0.9, "long", 0, 0, {{"gkyz_vol", 0.02}}, ""},
        {"a2", "NVDA", 65.0, 0.8, "long", 0, 0, {}, ""}
    };
    auto sBull = combiner.combine("NVDA", bull, {{"a1", 1.0}, {"a2", 1.0}});
    CHECK(sBull.score > 50.0);
    CHECK(sBull.verdict == "STRONG_BUY" || sBull.verdict == "BUY");
    CHECK_NEAR(sBull.gkyzVol, 0.02, 1e-6);

    // Amihud shock veto forces HOLD
    std::vector<quantariat::AlgoResult> shocked = {
        {"a1", "ILLQ", 80.0, 0.9, "long", 0, 0, {{"amihud_shock", 4.5}}, ""}
    };
    auto sShock = combiner.combine("ILLQ", shocked, {{"a1", 1.0}});
    CHECK(sShock.verdict == "HOLD");

    // Hysteresis: score=15 stays BUY when prevVerdict=BUY, but HOLD when prevVerdict=HOLD
    std::vector<quantariat::AlgoResult> mild = {
        {"a1", "MSFT", 9.0, 1.0, "long", 0, 0, {}, ""}
    };
    auto sFromHold = combiner.combine("MSFT", mild, {{"a1", 1.0}}, "HOLD");
    auto sFromBuy = combiner.combine("MSFT", mild, {{"a1", 1.0}}, "BUY");
    CHECK(sFromHold.score > 10.0 && sFromHold.score < 22.0);
    CHECK(sFromHold.verdict == "HOLD");
    CHECK(sFromBuy.verdict == "BUY");
}

}  // namespace

int main() {
    runTest("JsonRoundTrip", testJsonRoundTrip);
    runTest("YahooChartAndScreenerParsing", testYahooChartAndScreenerParsing);
    runTest("NewsParsing", testNewsParsing);
    runTest("UniverseManagerAndRepos", testUniverseManagerAndRepos);
    runTest("AlgoRegistryAndMonthDipR", testAlgoRegistryAndMonthDipR);
    runTest("SignalCombinerVetoesAndHysteresis", testSignalCombinerVetoesAndHysteresis);

    std::cout << "\nPhase 2 unit test summary: " << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
