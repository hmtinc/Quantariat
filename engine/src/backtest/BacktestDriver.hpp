#pragma once

#include "algos/AlgoRegistry.hpp"
#include "backtest/BacktestTypes.hpp"
#include "storage/Repositories.hpp"

#include <string>
#include <vector>

namespace quantariat {

class BacktestDriver {
public:
    // Load historical 1d OHLCV bars from SQLite (with optional YahooSource backfill).
    static BacktestBarMap loadBars(BarRepo& barRepo,
                                   const BacktestConfig& cfg,
                                   bool backfill = false,
                                   std::string* statusOut = nullptr);

    // Build BacktestBarMap directly from an in-memory map (used by unit tests).
    static BacktestBarMap buildBarMapFromMemory(
        const std::map<std::string, std::vector<Candle>>& barsByTicker,
        const std::vector<Candle>& benchmarkBars = {},
        const std::vector<Candle>& fxBars = {},
        double fallbackUsdCad = 1.38);

    // Write flat CSV (ticker,t,o,h,l,c,v) for _backtest_driver.R.
    static void writeBarsCsv(const BacktestBarMap& data, const std::string& path);

    // Parse flat CSV emitted by _backtest_driver.R into SignalTensor entries.
    static std::vector<AlgoResult> parseSignalCsvForAlgo(
        const std::string& algoId,
        const std::string& csvPath,
        SignalTensor& tensor);

    // Run all selected R scripts via code/algos/_backtest_driver.R (parallelized & cached).
    static SignalTensor runAlgos(const BacktestBarMap& data,
                                 const std::vector<AlgoMeta>& algos,
                                 const BacktestConfig& cfg,
                                 std::string* progressOut = nullptr);
};

}  // namespace quantariat