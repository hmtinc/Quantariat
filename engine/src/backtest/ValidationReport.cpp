#include "backtest/ValidationReport.hpp"

#include <algorithm>
#include <iomanip>
#include <map>
#include <sstream>

namespace quantariat {

ValidationSummary ValidationReport::compute(const std::vector<FillRecord>& trades) {
    ValidationSummary s;
    s.totalTrades = static_cast<int>(trades.size());

    std::map<std::string, std::pair<double, double>> openAvg;  // ticker -> {qty, avgPrice}
    for (const auto& f : trades) {
        s.totalFees += f.fee;
        if (f.side == "buy") {
            auto& [qty, avg] = openAvg[f.ticker];
            double newQty = qty + f.qty;
            if (newQty > 0.0) {
                avg = (qty * avg + f.qty * f.price) / newQty;
                qty = newQty;
            }
        } else if (f.side == "sell") {
            auto it = openAvg.find(f.ticker);
            if (it != openAvg.end() && it->second.first > 0.0) {
                double closedQty = std::min(f.qty, it->second.first);
                double pnl = closedQty * (f.price - it->second.second);
                s.grossPnl += pnl;
                ++s.roundTrips;
                if (pnl > 0.0) ++s.winningRoundTrips;
                it->second.first -= closedQty;
            }
        }
    }

    s.netPnl = s.grossPnl - s.totalFees;
    if (s.roundTrips > 0) {
        s.winRate = static_cast<double>(s.winningRoundTrips) / static_cast<double>(s.roundTrips);
    }
    return s;
}

std::string ValidationReport::formatText(const ValidationSummary& s) {
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(2)
        << "Validation Summary\n"
        << "  Total fills:   " << s.totalTrades << "\n"
        << "  Round trips:   " << s.roundTrips << "\n"
        << "  Win rate:      " << std::setprecision(1) << (s.winRate * 100.0) << "%\n"
        << std::setprecision(2)
        << "  Gross PnL:     $" << s.grossPnl << "\n"
        << "  Fees/Slippage: $" << s.totalFees << "\n"
        << "  Net PnL:       $" << s.netPnl << "\n";
    return oss.str();
}

}  // namespace quantariat
