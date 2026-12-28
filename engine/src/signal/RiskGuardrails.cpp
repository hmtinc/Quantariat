#include "signal/RiskGuardrails.hpp"

#include <algorithm>
#include <set>

namespace quantariat {

RiskGuardrails::RiskGuardrails(GuardrailConfig cfg) : cfg_(cfg) {}

double RiskGuardrails::computePositionSize(double cashAvailable,
                                           double equityTotal,
                                           double gkyzVol) const {
    const double maxPerStock = equityTotal * cfg_.maxPctPerStock;
    const double upperBound = std::min(cashAvailable, maxPerStock);
    if (upperBound + 1e-9 < cfg_.minOrderDollars) {
        return 0.0;
    }

    // Calmer volatility -> closer to upperBound; higher volatility -> closer to minOrderDollars.
    double volRatio = 1.0;
    if (gkyzVol > 0.0 && cfg_.targetGkyzVol > 0.0) {
        volRatio = std::clamp(cfg_.targetGkyzVol / gkyzVol, 0.0, 1.0);
    }
    double sized = cfg_.minOrderDollars + volRatio * (upperBound - cfg_.minOrderDollars);
    return std::clamp(sized, cfg_.minOrderDollars, upperBound);
}

std::vector<SizedOrder> RiskGuardrails::planEntries(
    const std::vector<CombinedSignal>& signals,
    const LedgerState& ledger,
    const std::vector<PositionRecord>& openPositions) const {
    std::set<std::string> held;
    for (const auto& p : openPositions) {
        if (p.status == "open") held.insert(p.ticker);
    }

    std::vector<CombinedSignal> candidates;
    for (const auto& s : signals) {
        if (s.verdict == "BUY" || s.verdict == "STRONG_BUY") {
            if (!held.count(s.ticker)) {
                candidates.push_back(s);
            }
        }
    }

    // Highest combined score first when cash is limited.
    std::sort(candidates.begin(), candidates.end(),
              [](const CombinedSignal& a, const CombinedSignal& b) {
                  return a.score > b.score;
              });

    std::vector<SizedOrder> orders;
    double remainingCash = ledger.cashAvailable;

    for (const auto& c : candidates) {
        double dollars = computePositionSize(remainingCash, ledger.equityTotal, c.gkyzVol);
        if (dollars <= 0.0) break;
        SizedOrder order;
        order.ticker = c.ticker;
        order.side = "buy";
        order.dollars = dollars;
        order.reason = "signal_buy";
        orders.push_back(std::move(order));
        remainingCash -= dollars;
    }

    return orders;
}

std::vector<SizedOrder> RiskGuardrails::planMaxHoldExits(
    const std::vector<PositionRecord>& openPositions,
    int64_t nowUnix) const {
    std::vector<SizedOrder> exits;
    const int64_t maxHoldSec = static_cast<int64_t>(cfg_.maxHoldHours) * 3600LL;
    for (const auto& p : openPositions) {
        if (p.status != "open") continue;
        if (nowUnix - p.openedAt >= maxHoldSec) {
            SizedOrder order;
            order.ticker = p.ticker;
            order.side = "sell";
            order.qty = p.qty;
            order.reason = "max_hold";
            exits.push_back(std::move(order));
        }
    }
    return exits;
}

bool RiskGuardrails::meetsMinHold(const PositionRecord& pos, int64_t nowUnix) const {
    if (cfg_.minHoldHours <= 0) return true;
    const int64_t minHoldSec = static_cast<int64_t>(cfg_.minHoldHours) * 3600LL;
    return (nowUnix - pos.openedAt) >= minHoldSec;
}

}  // namespace quantariat
