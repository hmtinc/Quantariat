#pragma once

#include "core/Types.hpp"

#include <string>
#include <vector>

namespace quantariat {

struct ValidationSummary {
    int totalTrades = 0;
    int roundTrips = 0;
    int winningRoundTrips = 0;
    double grossPnl = 0.0;
    double totalFees = 0.0;
    double netPnl = 0.0;
    double winRate = 0.0;
};

// Summarizes paper-trading fills (FIFO per ticker) net of fees/slippage.
class ValidationReport {
public:
    static ValidationSummary compute(const std::vector<FillRecord>& tradesOldestFirst);
    static std::string formatText(const ValidationSummary& s);
};

}  // namespace quantariat
