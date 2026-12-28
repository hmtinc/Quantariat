#include "core/Config.hpp"
#include "core/Logger.hpp"
#include "core/SecretsStore.hpp"
#include "daemon/LocalApiServer.hpp"
#include "data/OptionsSource.hpp"
#include "llm/PromptBuilder.hpp"
#include "storage/Repositories.hpp"
#include "storage/SqliteDatabase.hpp"

#include <atomic>
#include <cassert>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <string>

namespace {

void testParseYahooOptionsJson() {
    const std::string body = R"JSON({
      "optionChain": {
        "result": [
          {
            "quote": { "regularMarketPrice": 150.0 },
            "options": [
              {
                "expirationDate": 1799000000,
                "calls": [
                  {"strike": 145.0, "volume": 1000, "openInterest": 4000, "impliedVolatility": 0.42},
                  {"strike": 150.0, "volume": 2500, "openInterest": 8000, "impliedVolatility": 0.36},
                  {"strike": 155.0, "volume": null, "openInterest": null, "impliedVolatility": 0.34}
                ],
                "puts": [
                  {"strike": 150.0, "volume": 1750, "openInterest": 6000, "impliedVolatility": 0.40},
                  {"strike": 140.0, "openInterest": 2000}
                ]
              }
            ]
          }
        ]
      }
    })JSON";

    auto snap = quantariat::YahooOptionsSource::parseOptionsJson("AAPL", body, 1798400000);
    assert(snap.has_value());
    assert(snap->ticker == "AAPL");
    assert(snap->provider == "yahoo");
    assert(snap->expiryTime == 1799000000);
    assert(snap->callVolume == 3500);
    assert(snap->putVolume == 1750);
    assert(snap->callOpenInterest == 12000);
    assert(snap->putOpenInterest == 8000);
    assert(std::abs(snap->putCallRatio - 0.50) < 1e-6);
    // ATM strike is 150.0 (call IV 0.36, put IV 0.40 -> avg 0.38)
    assert(std::abs(snap->atmImpliedVol - 0.38) < 1e-6);
}

void testZeroCallVolumeAndUnsupportedTickers() {
    const std::string zeroCalls = R"JSON({
      "optionChain": {
        "result": [{
          "quote": { "regularMarketPrice": 50.0 },
          "options": [{
            "expirationDate": 1799000000,
            "calls": [{"strike": 50.0, "volume": 0, "openInterest": 100}],
            "puts": [{"strike": 50.0, "volume": 200, "openInterest": 300}]
          }]
        }]
      }
    })JSON";
    auto snap = quantariat::YahooOptionsSource::parseOptionsJson("XYZ", zeroCalls, 1000);
    assert(snap.has_value());
    assert(snap->putCallRatio < 0.0);  // guard against divide-by-zero

    assert(!quantariat::YahooOptionsSource::isSupportedTicker("SHOP.TO"));
    assert(!quantariat::YahooOptionsSource::isSupportedTicker("CAD=X"));
    assert(!quantariat::YahooOptionsSource::isSupportedTicker("MARKET"));
    assert(quantariat::YahooOptionsSource::isSupportedTicker("NVDA"));
}

void testFetch401RetryAnd429RateLimit() {
    int optionCalls = 0;
    const std::string okJson = R"JSON({
      "optionChain": {"result": [{"quote":{"regularMarketPrice":100.0},
        "options":[{"expirationDate":1799000000,
          "calls":[{"strike":100.0,"volume":500,"openInterest":1000,"impliedVolatility":0.30}],
          "puts":[{"strike":100.0,"volume":250,"openInterest":500,"impliedVolatility":0.30}]}]}]}
    })JSON";

    quantariat::YahooOptionsSource src("", [&](const std::string& url) -> quantariat::HttpResponse {
        if (url.find("getcrumb") != std::string::npos) {
            return {200, "crumb123", ""};
        }
        ++optionCalls;
        if (optionCalls == 1) return {401, "", "Unauthorized"};
        return {200, okJson, ""};
    });

    auto snap = src.fetchSummary("NVDA");
    assert(snap.has_value());
    assert(optionCalls == 2);  // retried once after 401
    assert(!src.lastWasRateLimited());

    // .TO ticker skipped without making any network call
    int before = optionCalls;
    assert(!src.fetchSummary("RY.TO").has_value());
    assert(optionCalls == before);

    // 429 rate-limit flag set
    quantariat::YahooOptionsSource rlSrc("", [&](const std::string& url) -> quantariat::HttpResponse {
        if (url.find("getcrumb") != std::string::npos) return {200, "c", ""};
        return {429, "", "Too Many Requests"};
    });
    assert(!rlSrc.fetchSummary("AAPL").has_value());
    assert(rlSrc.lastWasRateLimited());
}

void testRepoPromptAndApi() {
    auto tmpDir = std::filesystem::temp_directory_path() / "quantariat_test_options_api";
    std::filesystem::remove_all(tmpDir);
    std::filesystem::create_directories(tmpDir);

    quantariat::Config cfg;
    cfg.dataDir = tmpDir.string();
    quantariat::SqliteDatabase db(cfg.databasePath());
    db.initSchema(5000.0, "paper");

    quantariat::UniverseRepo uRepo(db);
    uRepo.upsert({"NVDA", "NASDAQ", quantariat::TickerTier::Hot, 50000000.0, true, 0});
    uRepo.upsert({"SHOP.TO", "TSX", quantariat::TickerTier::Hot, 20000000.0, true, 0});

    quantariat::OptionsRepo oRepo(db);
    quantariat::OptionsSnapshot s1;
    s1.ticker = "NVDA";
    s1.provider = "yahoo";
    s1.snapshotTime = 1798400000;
    s1.expiryTime = 1799000000;
    s1.underlyingPrice = 135.0;
    s1.callVolume = 42100;
    s1.putVolume = 19800;
    s1.callOpenInterest = 120500;
    s1.putOpenInterest = 88400;
    s1.putCallRatio = 0.47;
    s1.atmImpliedVol = 0.382;
    oRepo.insert(s1);

    auto latest = oRepo.latestForTicker("NVDA");
    assert(latest.has_value());
    assert(latest->callVolume == 42100);
    assert(!oRepo.latestForTicker("SHOP.TO").has_value());

    // PromptBuilder formatting
    quantariat::EvaluationRecord e1;
    e1.ticker = "NVDA";
    e1.score = 75.0;
    e1.verdict = "BUY";
    quantariat::EvaluationRecord e2;
    e2.ticker = "SHOP.TO";
    e2.score = 60.0;
    e2.verdict = "HOLD";
    std::map<std::string, quantariat::OptionsSnapshot> optMap{{"NVDA", *latest}};
    quantariat::LedgerState ledger{"paper", 5000.0, 5000.0, 0, 0.0};
    std::string prompt = quantariat::PromptBuilder::buildShortlistPrompt(
        {e1, e2}, {}, ledger, {}, 0, nullptr, {}, &optMap);
    assert(prompt.find("opt_calls=42100") != std::string::npos);
    assert(prompt.find("pc_ratio=0.47") != std::string::npos);
    assert(prompt.find("atm_iv=38.2%") != std::string::npos);

    // Local API endpoints
    quantariat::SecretsStore secrets;
    quantariat::Logger logger(cfg.logsDir());
    std::atomic<bool> paused{false};
    quantariat::LocalApiServer server(cfg, db, secrets, logger, paused);

    auto optList = server.handleRequest("GET", "/options", "");
    assert(optList.statusCode == 200);
    assert(optList.jsonBody.find("\"call_volume\":42100") != std::string::npos);

    auto postCfg = server.handleRequest(
        "POST", "/config/options",
        R"({"enabled":false,"provider":"yahoo","interval_sec":1800,"max_tickers_per_run":10,"only_during_market_hours":false})");
    assert(postCfg.statusCode == 200);
    assert(std::filesystem::exists(tmpDir / "options_config.json"));

    auto getCfg = server.handleRequest("GET", "/config/options", "");
    assert(getCfg.statusCode == 200);
    assert(getCfg.jsonBody.find("\"enabled\":false") != std::string::npos);
    assert(getCfg.jsonBody.find("\"max_tickers_per_run\":10") != std::string::npos);

    std::filesystem::remove_all(tmpDir);
}

}  // namespace

int main() {
    testParseYahooOptionsJson();
    testZeroCallVolumeAndUnsupportedTickers();
    testFetch401RetryAnd429RateLimit();
    testRepoPromptAndApi();
    std::cout << "options_unit_tests: ALL PASSED\n";
    return 0;
}
