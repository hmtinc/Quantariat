#pragma once

#include "backtest/BacktestTypes.hpp"

#include <string>
#include <vector>

namespace quantariat {

class BacktestMetrics {
public:
    static std::string formatDateUtc(int64_t unixSec);
    static int64_t parseDateUtc(const std::string& yyyyMmDd);

    static PortfolioMetrics computePortfolioMetrics(
        const std::vector<EquityPoint>& curve,
        const std::vector<ClosedTrade>& trades,
        double startingCash,
        double totalNotionalTraded,
        double endingFxUsdCad);

    static BenchmarkMetrics computeBenchmarkMetrics(
        const std::string& name,
        const std::vector<EquityPoint>& curve,
        bool isSpy,
        double startingCash,
        const PortfolioMetrics& strategyMetrics);

    static std::vector<CapitalScenario> buildCapitalScenarios(
        const PortfolioMetrics& metrics,
        const std::vector<double>& capitals = {5000.0, 10000.0, 25000.0, 50000.0, 100000.0});

    static double spearmanCorrelation(const std::vector<double>& x,
                                      const std::vector<double>& y);

    static std::vector<AlgoIcMetrics> computePerAlgoIc(
        const BacktestBarMap& data,
        const SignalTensor& tensor,
        const std::vector<int>& horizons = {1, 2, 3, 5},
        double longThreshold = 22.0);
};

}  // namespace quantariat