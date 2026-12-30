#pragma once

#include <string>
#include <vector>

namespace quantariat {

struct RssFeedEntry {
    std::string url;
    std::string tag;
};

struct Config {
    // [general]
    std::string dataDir;
    std::string algosDir = "algos";
    std::string rscriptPath = "Rscript";
    std::string logLevel = "info";

    // [universe]
    double minPrice = 5.0;
    double minAvgDollarVol = 10000000.0;
    bool includeTsx = true;
    int tsxMaxSymbols = 500;
    int tier1Max = 150;
    int tier2Max = 500;

    // [schedule]
    bool activeWindowEnabled = true;
    std::string activeWindowStartEt = "05:00";
    std::string activeWindowEndEt = "19:00";
    bool activeWindowWeekdaysOnly = true;
    bool tier1Enabled = true;
    int tier1IntervalSec = 300;
    bool tier2Enabled = true;
    int tier2IntervalSec = 3600;
    bool tier3AmEnabled = true;
    std::string tier3AmEt = "08:30";
    bool tier3MidEnabled = true;
    std::string tier3MidEt = "13:00";
    bool tier3Enabled = true;
    std::string tier3DailyEt = "16:30";
    bool newsScheduleEnabled = true;
    int newsIntervalSec = 3600;
    bool llmScheduleEnabled = true;
    int llmIntervalSec = 3600;
    int publishIntervalSec = 1200;
    std::string brokerSyncDailyEt = "17:00";

    // [risk]
    double startingCash = 5000.0;
    double maxPctPerStock = 0.10;
    double minOrderDollars = 250.0;
    int minHoldHours = 4;
    int maxHoldHours = 72;
    double paperSlippageBps = 15.0;
    double smallCapSlippageBps = 30.0;
    double consensusMinPct = 0.45;
    double minGkyzVol = 0.014;
    int maxOpenPositions = 6;
    int maxNewBuysPerDay = 2;
    double buyEnterThreshold = 35.0;
    bool blockClosedMarketTrades = false;

    // [llm]
    std::string llmMode = "single";  // "single" | "consensus" | "critic"
    std::vector<std::string> enabledProviders = {"agy"};
    std::string primaryProvider = "agy";
    std::string traderModel;  // optional explicit model ID placed at clients[0]
    bool reducedLlmOffHours = false;
    bool agyEnabled = true;
    std::string agyPath = "agy";
    std::vector<std::string> agyModels = {"gemini-helium-medium"};
    bool claudeEnabled = false;
    std::string claudePath = "claude";
    std::vector<std::string> claudeModels = {"sonnet"};
    bool lmstudioEnabled = false;
    std::string lmstudioEndpoint = "http://127.0.0.1:1234";
    std::vector<std::string> lmstudioModels;

    // [broker]
    std::string activeBrokerMode = "paper";  // "paper" | "ibkr" | "questrade"

    // [publish]
    bool publishEnabled = false;
    std::string gitRepoPath;
    std::string publishSubfolder = "quantariat";

    // [news]
    bool yahooNewsEnabled = true;
    bool rssEnabled = false;
    std::vector<RssFeedEntry> rssFeeds;
    bool includeGeneralMacro = true;
    int newsLookbackHours = 48;
    int maxHeadlinesPerTicker = 5;
    int maxMarketHeadlines = 5;
    int newsCharBudget = 6000;

    // [options]
    bool optionsEnabled = true;
    std::string optionsProvider = "yahoo";
    int optionsIntervalSec = 1800;
    int optionsMaxTickers = 15;
    bool optionsOnlyMarketHours = true;

    // Resolved runtime metadata
    std::string loadedFrom;

    std::string resolvedDataDir() const;
    std::string databasePath() const;
    std::string logsDir() const;

    static Config loadFromFile(const std::string& path);
    static Config loadDefault(const std::string& explicitPath = "");
    static std::string defaultDataDir();
};

}  // namespace quantariat
