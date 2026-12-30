#pragma once

#include "core/Types.hpp"
#include "storage/Repositories.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace quantariat {

struct GuardrailConfig {
    double maxPctPerStock = 0.10;
    double minOrderDollars = 250.0;
    int minHoldHours = 4;
    int maxHoldHours = 72;
    int maxOpenPositions = 0;   // 0 = unlimited (set from cfg.maxOpenPositions)
    int maxNewBuysPerDay = 0;   // 0 = unlimited (set from cfg.maxNewBuysPerDay)
    double minGkyzVol = 0.0;    // 0.0 = disabled (set from cfg.minGkyzVol)
    double targetGkyzVol = 0.02;  // 2% daily vol baseline for scaling
};

struct SizedOrder {
    std::string ticker;
    std::string side;  // "buy" | "sell"
    double dollars = 0.0;
    double qty = 0.0;
    std::string reason;
};

class RiskGuardrails {
public:
    explicit RiskGuardrails(GuardrailConfig cfg = {});

    // GKYZ volatility-aware sizing strictly bounded within [minOrderDollars, maxPct * equity].
    // Returns 0.0 if cash < minOrderDollars or max allowed < minOrderDollars.
    double computePositionSize(double cashAvailable,
                               double equityTotal,
                               double gkyzVol) const;

    // Orders approved buy signals highest-score-first within available cash and caps.
    std::vector<SizedOrder> planEntries(const std::vector<CombinedSignal>& signals,
                                        const LedgerState& ledger,
                                        const std::vector<PositionRecord>& openPositions,
                                        int buysToday = 0) const;

    // Returns sell orders for any open position exceeding maxHoldHours.
    std::vector<SizedOrder> planMaxHoldExits(const std::vector<PositionRecord>& openPositions,
                                             int64_t nowUnix) const;

    // Returns true if the position has met the minimum hold period for discretionary LLM sells.
    bool meetsMinHold(const PositionRecord& pos, int64_t nowUnix) const;

    const GuardrailConfig& config() const { return cfg_; }

private:
    GuardrailConfig cfg_;
};

}  // namespace quantariat
