#pragma once

#include "algos/AlgoRegistry.hpp"
#include "core/Types.hpp"
#include "signal/RiskGuardrails.hpp"
#include "signal/SignalCombiner.hpp"

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace quantariat {

enum class FillMode {
    NextOpen,   // Realistic: signal at close[t], fill at open[t+1]
    SameClose   // Optional: signal at close[t], fill at close[t]
};

enum class TieBreakMode {
    StopFirst,   // Conservative default when low[t] <= stop and high[t] >= target
    TargetFirst
};

struct BacktestConfig {
    int64_t fromUnix = 0;
    int64_t toUnix = 0;
    int windowBars = 265;
    int warmupBars = 65;

    std::vector<std::string> tickers;
    std::string benchmarkTicker = "SPY";
    std::string fxTicker = "CAD=X";
    double fallbackUsdCad = 1.38;

    FillMode fillMode = FillMode::NextOpen;
    TieBreakMode tieBreak = TieBreakMode::StopFirst;
    bool wholeShares = false;

    double startingCash = 5000.0;
    double slippageBps = 15.0;
    double smallCapSlippageBps = 30.0;
    double smallCapAvgDollarVol = 5000000.0;

    CombinerConfig combiner;
    GuardrailConfig guardrails;

    bool useCache = true;
    std::string cacheDir;
    std::string algosDir = "algos";
    std::string rscriptPath = "Rscript";
    int maxParallelAlgos = 4;

    bool runAbV2 = false;
    bool runAblation = false;
    bool runSweep = false;
    bool runWalkForward = false;
    int wfTrainDays = 120;
    int wfTestDays = 40;
};

struct BacktestBarMap {
    // Sorted unique trading timestamps across the universe.
    std::vector<int64_t> dates;
    // ticker -> sorted daily candles.
    std::map<std::string, std::vector<Candle>> barsByTicker;
    // ticker -> date -> index into barsByTicker[ticker].
    std::map<std::string, std::map<int64_t, size_t>> indexByTickerDate;
    // Benchmark candles (e.g. SPY) and FX candles (CAD=X).
    std::vector<Candle> benchmarkBars;
    std::vector<Candle> fxBars;
    bool usedFallbackFx = false;
};

struct CachedSignalRow {
    int64_t t = 0;
    std::string ticker;
    std::string algoId;
    AlgoResult result;
};

struct SignalTensor {
    // algoId -> AlgoMeta
    std::vector<AlgoMeta> algos;
    // t -> ticker -> vector<AlgoResult>
    std::map<int64_t, std::map<std::string, std::vector<AlgoResult>>> byDateTicker;
    // Unique sorted dates present in the tensor.
    std::vector<int64_t> dates;
};

struct ClosedTrade {
    std::string ticker;
    int64_t entryDate = 0;
    int64_t exitDate = 0;
    double qty = 0.0;
    double entryPriceNative = 0.0;
    double exitPriceNative = 0.0;
    double entryFx = 1.0;
    double exitFx = 1.0;
    double entryCostCad = 0.0;
    double exitProceedsCad = 0.0;
    double grossPnlCad = 0.0;
    double feesCad = 0.0;
    double netPnlCad = 0.0;
    double returnPct = 0.0;
    double holdDays = 0.0;
    std::string exitReason;  // "stop" | "target" | "max_hold" | "signal_reversal" | "eod_mark"
    double entryScore = 0.0;
};

struct EquityPoint {
    int64_t t = 0;
    std::string date;
    double equity = 0.0;
    double cash = 0.0;
    double drawdown = 0.0;       // negative fraction, e.g. -0.08
    double cumulativeProfit = 0.0;
    int openPositions = 0;
    double benchmarkEquity = 0.0;
    double equalWeightEquity = 0.0;
};

struct PortfolioMetrics {
    double startingEquity = 0.0;
    double endingEquity = 0.0;
    double grossProfitDollars = 0.0;
    double totalSlippageFees = 0.0;
    double netProfitDollars = 0.0;
    double avgMonthlyProfitDollars = 0.0;
    double avgWeeklyProfitDollars = 0.0;
    double annualizedProfitDollars = 0.0;
    double bestDayProfitDollars = 0.0;
    double worstDayProfitDollars = 0.0;
    double bestTradeProfitDollars = 0.0;
    double worstTradeProfitDollars = 0.0;
    double avgTradeProfitDollars = 0.0;
    double avgWinDollars = 0.0;
    double avgLossDollars = 0.0;

    double totalReturn = 0.0;    // fraction, e.g. 0.15 = +15%
    double cagr = 0.0;
    double sharpe = 0.0;
    double sortino = 0.0;
    double calmar = 0.0;
    double maxDrawdown = 0.0;    // positive fraction, e.g. 0.12 = 12%
    double maxDrawdownDollars = 0.0;
    int maxDrawdownDurationDays = 0;

    int tradingDays = 0;
    int tradeCount = 0;
    int winningTrades = 0;
    int losingTrades = 0;
    double winRate = 0.0;
    double profitFactor = 0.0;
    double avgHoldDays = 0.0;
    double turnover = 0.0;
    double endingFxUsdCad = 1.38;
};

struct BenchmarkMetrics {
    std::string name;
    double startingEquity = 0.0;
    double endingEquity = 0.0;
    double netProfitDollars = 0.0;
    double totalReturn = 0.0;
    double cagr = 0.0;
    double sharpe = 0.0;
    double maxDrawdown = 0.0;
    double excessProfitDollars = 0.0;
    double excessReturn = 0.0;
};

struct CapitalScenario {
    double startingCash = 0.0;
    double endingEquity = 0.0;
    double netProfitDollars = 0.0;
    double monthlyProfitDollars = 0.0;
    double maxDrawdownDollars = 0.0;
};

struct HorizonIcStats {
    int horizonDays = 1;
    double meanRankIc = 0.0;
    double stdRankIc = 0.0;
    double ir = 0.0;
    double tStat = 0.0;
    double hitRate = 0.0;
    double meanLongReturn = 0.0;
    int sampleDays = 0;
};

struct AlgoIcMetrics {
    std::string algoId;
    std::string name;
    double weight = 0.0;
    bool enabled = true;
    std::vector<HorizonIcStats> horizons;  // 1d, 2d, 3d, 5d
};

struct AblationEntry {
    std::string label;
    std::string droppedAlgo;
    double netProfitDollars = 0.0;
    double deltaProfitDollars = 0.0;
    double totalReturn = 0.0;
    double cagr = 0.0;
    double sharpe = 0.0;
    double deltaSharpe = 0.0;
    double maxDrawdown = 0.0;
    double deltaMaxDrawdown = 0.0;
    double winRate = 0.0;
    int tradeCount = 0;
};

struct SweepEntry {
    double minGkyzVol = 0.0;
    double buyEnterThreshold = 0.0;
    int maxOpenPositions = 0;
    double netProfitDollars = 0.0;
    double totalReturn = 0.0;
    double sharpe = 0.0;
    double maxDrawdown = 0.0;
    double winRate = 0.0;
    int tradeCount = 0;
};

struct WalkForwardFold {
    int foldIndex = 0;
    std::string trainFrom;
    std::string trainTo;
    std::string testFrom;
    std::string testTo;
    double chosenBuyThreshold = 35.0;
    double chosenMinGkyzVol = 0.014;
    double trainNetProfit = 0.0;
    double trainSharpe = 0.0;
    double testNetProfit = 0.0;
    double testReturn = 0.0;
    double testSharpe = 0.0;
    double testMaxDrawdown = 0.0;
    int testTrades = 0;
};

struct BacktestRunResult {
    PortfolioMetrics metrics;
    BenchmarkMetrics spyBenchmark;
    BenchmarkMetrics ewBenchmark;
    std::vector<EquityPoint> equityCurve;
    std::vector<ClosedTrade> trades;
    std::vector<CapitalScenario> capitalScenarios;
};

struct BacktestReport {
    std::string fromDate;
    std::string toDate;
    std::string fillModeStr;
    std::string tieBreakStr;
    bool wholeShares = false;
    double slippageBps = 15.0;
    double smallCapSlippageBps = 30.0;
    int tickerCount = 0;
    int missingBarsCount = 0;
    bool usedFallbackFx = false;
    double fxUsdCadUsed = 1.38;
    std::string survivorshipBiasWarning =
        "WARNING: Universe uses current active tickers; delisted/merged stocks are excluded, "
        "which can overstate historical profit and win rate (survivorship bias).";

    BacktestRunResult primary;
    std::vector<AlgoIcMetrics> perAlgoIc;

    bool hasAbV2 = false;
    AblationEntry abBaseline;
    AblationEntry abWithV2;

    std::vector<AblationEntry> ablation;
    std::vector<SweepEntry> sweep;

    bool hasWalkForward = false;
    std::vector<WalkForwardFold> walkForwardFolds;
    PortfolioMetrics walkForwardOosMetrics;
};

}  // namespace quantariat