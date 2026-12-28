#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace quantariat {

enum class TickerTier {
    Hot,
    Warm,
    Cold
};

inline std::string toString(TickerTier tier) {
    switch (tier) {
        case TickerTier::Hot:  return "hot";
        case TickerTier::Warm: return "warm";
        case TickerTier::Cold: return "cold";
    }
    return "cold";
}

struct Candle {
    int64_t t = 0;
    double o = 0.0;
    double h = 0.0;
    double l = 0.0;
    double c = 0.0;
    double v = 0.0;
};

struct AlgoResult {
    std::string algoId;
    std::string ticker;
    double score = 0.0;       // [-100, +100]
    double confidence = 0.0;  // [0, 1]
    std::string side;         // "long" | "short" | "hold"
    double stop = 0.0;
    double target = 0.0;
    std::map<std::string, double> diagnostics;
    std::string note;
};

struct CombinedSignal {
    std::string ticker;
    double score = 0.0;       // [-100, +100]
    std::string verdict;      // "STRONG_BUY" | "BUY" | "HOLD" | "SELL" | "STRONG_SELL"
    double consensus = 0.0;   // [0, 1]
    double gkyzVol = 0.0;
    double ouHalfLife = 0.0;
    double amihudShock = 0.0;
    double permEntropy = 0.0;
    std::vector<AlgoResult> breakdown;
};

struct OrderProposal {
    std::string ticker;
    std::string side;         // "buy" | "sell"
    double targetDollars = 0.0;
    std::string reason;
    std::vector<std::string> llmApprovals;
};

struct FillRecord {
    int64_t t = 0;
    std::string ticker;
    std::string side;         // "buy" | "sell"
    std::string broker;       // "paper" | "ibkr" | "questrade"
    double qty = 0.0;
    double price = 0.0;
    double fee = 0.0;
    bool isPaper = true;
};

struct LedgerState {
    std::string activeMode = "paper";
    double cashAvailable = 5000.0;
    double equityTotal = 5000.0;
    int64_t lastBrokerSyncAt = 0;
    double lastSyncDrift = 0.0;
};

}  // namespace quantariat
