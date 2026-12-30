#pragma once

#include "backtest/BacktestTypes.hpp"

#include <map>
#include <string>
#include <vector>

namespace quantariat {

class BacktestEngine {
public:
    // Run a single chronological point-in-time replay using the real SignalCombiner
    // and RiskGuardrails over the precomputed SignalTensor.
    static BacktestRunResult run(const BacktestBarMap& data,
                                 const SignalTensor& tensor,
                                 const BacktestConfig& cfg,
                                 const std::map<std::string, double>& weightOverrides = {},
                                 int64_t overrideFromUnix = 0,
                                 int64_t overrideToUnix = 0);

    // Run full report including optional per-algo IC, v2 A/B, leave-one-out ablation,
    // parameter sweep, and rolling walk-forward validation.
    static BacktestReport runFullReport(const BacktestBarMap& data,
                                        const SignalTensor& tensor,
                                        const BacktestConfig& cfg);
};

}  // namespace quantariat