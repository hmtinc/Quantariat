#pragma once

#include "core/Types.hpp"

#include <map>
#include <string>
#include <vector>

namespace quantariat {

struct CombinerConfig {
    double consensusMinPct = 0.45;
    double amihudVetoThreshold = 3.0;
    double buyEnterThreshold = 22.0;
    double buyExitThreshold = 10.0;
    double strongBuyThreshold = 65.0;
    double sellEnterThreshold = -22.0;
    double sellExitThreshold = -10.0;
    double strongSellThreshold = -65.0;
    double tanhScale = 60.0;
};

class SignalCombiner {
public:
    explicit SignalCombiner(CombinerConfig cfg = {});

    CombinedSignal combine(const std::string& ticker,
                           const std::vector<AlgoResult>& results,
                           const std::map<std::string, double>& weights,
                           const std::string& prevVerdict = "HOLD") const;

private:
    CombinerConfig cfg_;
};

}  // namespace quantariat
