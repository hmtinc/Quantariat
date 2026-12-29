#include "signal/SignalCombiner.hpp"

#include <algorithm>
#include <cmath>

namespace quantariat {

SignalCombiner::SignalCombiner(CombinerConfig cfg) : cfg_(cfg) {}

CombinedSignal SignalCombiner::combine(const std::string& ticker,
                                       const std::vector<AlgoResult>& results,
                                       const std::map<std::string, double>& weights,
                                       const std::string& prevVerdict) const {
    CombinedSignal out;
    out.ticker = ticker;
    out.verdict = "HOLD";
    out.breakdown = results;

    if (results.empty()) {
        return out;
    }

    double weightedSum = 0.0;
    double totalWeight = 0.0;
    int activeDirectional = 0;
    int bullVotes = 0;
    int bearVotes = 0;

    for (const auto& r : results) {
        auto wit = weights.find(r.algoId);
        double w = (wit != weights.end()) ? wit->second : 1.0;
        if (w <= 0.0) continue;

        double conf = std::clamp(r.confidence, 0.0, 1.0);
        double effectiveW = w * (0.25 + 0.75 * conf);
        weightedSum += r.score * effectiveW;
        totalWeight += effectiveW;

        if (r.score > 5.0) {
            ++bullVotes;
            ++activeDirectional;
        } else if (r.score < -5.0) {
            ++bearVotes;
            ++activeDirectional;
        }

        // Propagate latest regime diagnostics if reported by any script.
        auto getDiag = [&](const char* key, double& dest) {
            auto it = r.diagnostics.find(key);
            if (it != r.diagnostics.end() && std::isfinite(it->second)) {
                dest = it->second;
            }
        };
        getDiag("gkyz_vol", out.gkyzVol);
        getDiag("ou_half_life", out.ouHalfLife);
        getDiag("amihud_shock", out.amihudShock);
        getDiag("perm_entropy", out.permEntropy);
    }

    if (totalWeight <= 0.0) {
        return out;
    }

    double rawAvg = weightedSum / totalWeight;
    out.score = 100.0 * std::tanh(rawAvg / std::max(1.0, cfg_.tanhScale));

    if (activeDirectional > 0) {
        out.consensus = static_cast<double>(std::max(bullVotes, bearVotes)) /
                        static_cast<double>(activeDirectional);
    } else {
        out.consensus = 0.0;
    }

    // Hard HOLD vetoes: severe disagreement OR Amihud illiquidity shock.
    if (out.amihudShock >= cfg_.amihudVetoThreshold) {
        out.verdict = "HOLD";
        return out;
    }
    if (activeDirectional >= 2 && out.consensus < cfg_.consensusMinPct) {
        out.verdict = "HOLD";
        return out;
    }
    // Low-volatility floor: don't emit BUY/STRONG_BUY on sleepy stocks whose daily range
    // can barely clear round-trip slippage over a 1-3 day hold.
    if (cfg_.minGkyzVol > 0.0 && out.gkyzVol > 0.0 && out.gkyzVol < cfg_.minGkyzVol && out.score > 0.0) {
        out.verdict = "HOLD";
        return out;
    }

    const bool wasLong = (prevVerdict == "BUY" || prevVerdict == "STRONG_BUY");
    const bool wasShort = (prevVerdict == "SELL" || prevVerdict == "STRONG_SELL");

    if (out.score >= cfg_.strongBuyThreshold) {
        out.verdict = "STRONG_BUY";
    } else if (out.score >= cfg_.buyEnterThreshold ||
               (wasLong && out.score >= cfg_.buyExitThreshold)) {
        out.verdict = "BUY";
    } else if (out.score <= cfg_.strongSellThreshold) {
        out.verdict = "STRONG_SELL";
    } else if (out.score <= cfg_.sellEnterThreshold ||
               (wasShort && out.score <= cfg_.sellExitThreshold)) {
        out.verdict = "SELL";
    } else {
        out.verdict = "HOLD";
    }

    return out;
}

}  // namespace quantariat
