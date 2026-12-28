#include "core/Config.hpp"
#include "core/Logger.hpp"
#include "core/SecretsStore.hpp"
#include "daemon/LocalApiServer.hpp"
#include "data/NewsSources.hpp"
#include "llm/PromptBuilder.hpp"
#include "storage/Repositories.hpp"
#include "storage/SqliteDatabase.hpp"

#include <atomic>
#include <cassert>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

namespace {

void testSanitizeAndWordBoundary() {
    std::string raw = "<b>Fed</b>\n  signals   rate pause\tsoon  " + std::string(200, 'x');
    std::string clean = quantariat::RssNewsSource::sanitizeTitle(raw, 160);
    assert(clean.find('<') == std::string::npos);
    assert(clean.find('\n') == std::string::npos);
    assert(clean.size() == 160);
    assert(clean.substr(clean.size() - 3) == "...");

    assert(!quantariat::RssNewsSource::containsTickerWordBoundary("EVERY investor watches oil", "RY"));
    assert(quantariat::RssNewsSource::containsTickerWordBoundary("RY reports record earnings", "RY"));
    assert(quantariat::RssNewsSource::containsTickerWordBoundary("Bullish on $NVDA today", "NVDA"));
    assert(quantariat::RssNewsSource::containsTickerWordBoundary("SHOP.TO expands platform", "SHOP.TO"));
}

void testRssSingleFetchClassification() {
    int fetchCount = 0;
    const std::string xml =
        "<rss><channel>"
        "<item><title>NVDA unveils new chip</title><link>https://example.com/1</link></item>"
        "<item><title>NVDA unveils new chip</title><link>https://example.com/1-dup</link></item>"
        "<item><title>EVERY central bank watches inflation</title><link>https://example.com/2</link></item>"
        "<item><title>Oil surges on global supply fears</title><link>https://example.com/3</link></item>"
        "</channel></rss>";

    quantariat::RssNewsSource src(
        std::vector<quantariat::RssFeedEntry>{{"https://feed.example.com/rss", "CBC Business"}},
        [&](const std::string&) {
            ++fetchCount;
            return quantariat::HttpResponse{200, xml, ""};
        });

    auto items = src.fetchAllClassified({"NVDA", "RY", "AAPL"}, 0, true);
    assert(fetchCount == 1);  // Fetched ONCE for all tickers

    int nvdaCount = 0;
    int ryCount = 0;
    int marketCount = 0;
    for (const auto& h : items) {
        assert(h.source == "rss:CBC Business");
        if (h.ticker == "NVDA") ++nvdaCount;
        if (h.ticker == "RY") ++ryCount;
        if (h.ticker == "MARKET") ++marketCount;
    }
    assert(nvdaCount == 1);   // duplicate title deduped
    assert(ryCount == 0);     // "EVERY" did not match "RY"
    assert(marketCount == 2); // 2 unmatched general macro items
}

void testPromptBuilderMarketAndBudget() {
    quantariat::EvaluationRecord e1;
    e1.ticker = "NVDA";
    e1.score = 80.0;
    e1.verdict = "BUY";
    quantariat::EvaluationRecord e2;
    e2.ticker = "AAPL";
    e2.score = 70.0;
    e2.verdict = "HOLD";

    std::map<std::string, std::vector<quantariat::Headline>> news;
    news["MARKET"] = {
        {"MARKET", "rss", "Fed holds rates steady", "https://m/1", 200, 200},
        {"MARKET", "rss", "CPI comes in cool", "https://m/2", 190, 200}
    };
    news["NVDA"] = {
        {"NVDA", "yahoo", "NVDA headline one " + std::string(40, 'a'), "https://n/1", 200, 200},
        {"NVDA", "yahoo", "NVDA headline two " + std::string(40, 'b'), "https://n/2", 190, 200}
    };
    news["AAPL"] = {
        {"AAPL", "yahoo", "AAPL headline one " + std::string(40, 'c'), "https://a/1", 200, 200},
        {"AAPL", "yahoo", "AAPL headline two " + std::string(40, 'd'), "https://a/2", 190, 200}
    };

    quantariat::LedgerState ledger{"paper", 5000.0, 5000.0, 0, 0.0};
    quantariat::NewsPromptLimits limits;
    limits.includeGeneralMacro = true;
    limits.maxHeadlinesPerTicker = 2;
    limits.maxMarketHeadlines = 1;
    limits.newsCharBudget = 220;

    std::string prompt = quantariat::PromptBuilder::buildShortlistPrompt(
        {e1, e2}, news, ledger, {}, 0, nullptr, limits);
    assert(prompt.find("[MARKET]") != std::string::npos);
    assert(prompt.find("Fed holds rates steady") != std::string::npos);
    assert(prompt.find("CPI comes in cool") == std::string::npos);
    // Round-robin fits first headline of NVDA and AAPL before second headline of NVDA
    assert(prompt.find("NVDA headline one") != std::string::npos);
    assert(prompt.find("AAPL headline one") != std::string::npos);
    assert(prompt.find("NVDA headline two") == std::string::npos);
}

void testNewsApiEndpointsAndValidation() {
    auto tmpDir = std::filesystem::temp_directory_path() / "quantariat_test_news_api";
    std::filesystem::remove_all(tmpDir);
    std::filesystem::create_directories(tmpDir);

    quantariat::Config cfg;
    cfg.dataDir = tmpDir.string();
    quantariat::SqliteDatabase db(cfg.databasePath());
    db.initSchema(5000.0, "paper");
    quantariat::SecretsStore secrets;
    quantariat::Logger logger(cfg.logsDir());
    std::atomic<bool> paused{false};

    quantariat::LocalApiServer server(cfg, db, secrets, logger, paused);

    // Invalid URL scheme rejected
    auto bad = server.handleRequest("POST", "/config/news",
                                    R"({"rss_feeds":["ftp://bad.example.com/feed"]})");
    assert(bad.statusCode == 400);

    // Valid tagged feed config persisted
    auto ok = server.handleRequest(
        "POST", "/config/news",
        R"({"yahoo_news_enabled":true,"rss_enabled":true,"rss_feeds":[{"url":"https://feeds.bbci.co.uk/news/business/rss.xml","tag":"BBC Business"}],"include_general_macro":true,"lookback_hours":24,"max_headlines_per_ticker":4,"max_market_headlines":3,"news_char_budget":4000})");
    assert(ok.statusCode == 200);
    assert(std::filesystem::exists(tmpDir / "news_config.json"));

    auto getCfg = server.handleRequest("GET", "/config/news", "");
    assert(getCfg.statusCode == 200);
    assert(getCfg.jsonBody.find("feeds.bbci.co.uk") != std::string::npos);
    assert(getCfg.jsonBody.find("BBC Business") != std::string::npos);
    assert(getCfg.jsonBody.find("\"news_char_budget\":4000") != std::string::npos);

    // Cached headlines filtering
    quantariat::UniverseRepo uRepo(db);
    uRepo.upsert({"NVDA", "NASDAQ", quantariat::TickerTier::Hot, 10000000.0, true, 0});
    quantariat::NewsRepo nRepo(db);
    nRepo.insertIgnore({"MARKET", "rss", "Global markets rally", "https://ex/m1", 200, 200});
    nRepo.insertIgnore({"NVDA", "yahoo", "NVDA earnings beat", "https://ex/n1", 100, 210});
    // Ensure high-volume newer MARKET rows never crowd out older stock headlines in GET /news.
    for (int i = 0; i < 60; ++i) {
        nRepo.insertIgnore({"MARKET", "rss", "Macro item " + std::to_string(i),
                            "https://ex/macro/" + std::to_string(i), 500 + i, 500 + i});
    }
    assert(uRepo.listAllActive().size() == 1);  // MARKET sentinel stays inactive

    auto allNews = server.handleRequest("GET", "/news", "");
    assert(allNews.statusCode == 200);
    assert(allNews.jsonBody.find("Macro item 59") != std::string::npos);
    assert(allNews.jsonBody.find("NVDA earnings beat") != std::string::npos);

    auto marketOnly = server.handleRequest("GET", "/news?ticker=market", "");
    assert(marketOnly.statusCode == 200);
    assert(marketOnly.jsonBody.find("Macro item 59") != std::string::npos);
    assert(marketOnly.jsonBody.find("NVDA earnings beat") == std::string::npos);

    std::filesystem::remove_all(tmpDir);
}

}  // namespace

int main() {
    testSanitizeAndWordBoundary();
    testRssSingleFetchClassification();
    testPromptBuilderMarketAndBudget();
    testNewsApiEndpointsAndValidation();
    std::cout << "news_unit_tests: ALL PASSED\n";
    return 0;
}
