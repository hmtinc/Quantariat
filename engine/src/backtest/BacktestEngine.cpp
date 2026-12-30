#include "backtest/BacktestEngine.hpp"

#include "backtest/BacktestMetrics.hpp"

#include <algorithm>
#include <cmath>
#include <set>

namespace quantariat {
namespace {

bool isCadTicker(const std::string& tk) {
    return tk.size() > 3 && tk.substr(tk.size() - 3) == ".TO";
}

double lookupFxAt(const std::vector<Candle>& fxBars, int64_t t, double fallback) {
    if (fxBars.empty()) return fallback > 0.0 ? fallback : 1.38;
    // Latest FX close with timestamp <= t (zero look-ahead).
    auto it = std::upper_bound(
        fxBars.begin(), fxBars.end(), t,
        [](int64_t ts, const Candle& c) { return ts < c.t; });
    if (it == fxBars.begin()) {
        return fxBars.front().c > 0.0 ? fxBars.front().c : fallback;
    }
    --it;
    return it->c > 0.0 ? it->c : fallback;
}

double lookupCloseAt(const std::vector<Candle>& bars, int64_t t) {
    if (bars.empty()) return 0.0;
    auto it = std::upper_bound(
        bars.begin(), bars.end(), t,
        [](int64_t ts, const Candle& c) { return ts < c.t; });
    if (it == bars.begin()) return 0.0;
    --it;
    return it->c;
}

double trailingAvgDollarVol(const std::vector<Candle>& bars, size_t idx, size_t lookback = 20) {
    if (bars.empty() || idx >= bars.size()) return 1e9;
    size_t start = (idx + 1 > lookback) ? (idx + 1 - lookback) : 0;
    double sum = 0.0;
    size_t count = 0;
    for (size_t i = start; i <= idx; ++i) {
        sum += bars[i].c * bars[i].v;
        ++count;
    }
    return count > 0 ? (sum / static_cast<double>(count)) : 1e9;
}

std::pair<double, double> aggregateStopTarget(const std::vector<AlgoResult>& results,
                                              double entryPriceNative) {
    double stopSum = 0.0;
    int stopCount = 0;
    double targetSum = 0.0;
    int targetCount = 0;
    for (const auto& r : results) {
        if (r.score > 5.0) {
            if (r.stop > 0.0 && r.stop < entryPriceNative) {
                stopSum += r.stop;
                ++stopCount;
            }
            if (r.target > entryPriceNative) {
                targetSum += r.target;
                ++targetCount;
            }
        }
    }
    double stop = (stopCount > 0) ? (stopSum / stopCount) : (entryPriceNative * 0.95);
    double target = (targetCount > 0) ? (targetSum / targetCount) : (entryPriceNative * 1.07);
    return {stop, target};
}

struct OpenPos {
    std::string ticker;
    int64_t openedAt = 0;
    double qty = 0.0;
    double entryPriceNative = 0.0;
    double entryFx = 1.0;
    double entryFeeCad = 0.0;
    double entryCostCad = 0.0;
    double stopNative = 0.0;
    double targetNative = 0.0;
    double entryScore = 0.0;
    bool openedToday = false;
};

struct PendingEntry {
    std::string ticker;
    double dollarsCad = 0.0;
    double score = 0.0;
    std::vector<AlgoResult> algoResults;
};

struct PendingExit {
    std::string ticker;
    std::string reason;
};

std::map<std::string, double> buildActiveWeights(
    const SignalTensor& tensor,
    const std::map<std::string, double>& overrides) {
    std::map<std::string, double> w;
    for (const auto& a : tensor.algos) {
        auto it = overrides.find(a.id);
        if (it != overrides.end()) {
            w[a.id] = it->second;
        } else {
            w[a.id] = a.enabled ? a.weight : 0.0;
        }
    }
    return w;
}

}  // namespace

BacktestRunResult BacktestEngine::run(const BacktestBarMap& data,
                                      const SignalTensor& tensor,
                                      const BacktestConfig& cfg,
                                      const std::map<std::string, double>& weightOverrides,
                                      int64_t overrideFromUnix,
                                      int64_t overrideToUnix) {
    BacktestRunResult result;
    const int64_t fromTs = (overrideFromUnix > 0) ? overrideFromUnix : cfg.fromUnix;
    const int64_t toTs = (overrideToUnix > 0) ? overrideToUnix : cfg.toUnix;

    std::vector<int64_t> dates;
    for (int64_t d : tensor.dates) {
        if ((fromTs <= 0 || d >= fromTs) && (toTs <= 0 || d <= toTs)) {
            dates.push_back(d);
        }
    }
    if (dates.empty()) {
        for (int64_t d : data.dates) {
            if ((fromTs <= 0 || d >= fromTs) && (toTs <= 0 || d <= toTs)) {
                dates.push_back(d);
            }
        }
    }
    if (dates.empty()) {
        result.metrics.startingEquity = cfg.startingCash;
        result.metrics.endingEquity = cfg.startingCash;
        return result;
    }

    const auto weights = buildActiveWeights(tensor, weightOverrides);
    SignalCombiner combiner(cfg.combiner);
    RiskGuardrails guardrails(cfg.guardrails);

    double cashCad = cfg.startingCash;
    double totalNotionalCad = 0.0;
    double peakEquity = cfg.startingCash;

    std::map<std::string, OpenPos> positions;
    std::map<std::string, std::string> prevVerdict;
    std::map<std::string, double> lastKnownCloseNative;

    std::vector<PendingEntry> pendingEntries;
    std::vector<PendingExit> pendingExits;

    // Benchmark anchors (set on first date with a valid price).
    double spyBase = 0.0;
    std::map<std::string, double> ewBase;
    for (const auto& [tk, bars] : data.barsByTicker) {
        double c0 = lookupCloseAt(bars, dates.front());
        if (c0 > 0.0) {
            double fx0 = isCadTicker(tk) ? 1.0 : lookupFxAt(data.fxBars, dates.front(), cfg.fallbackUsdCad);
            ewBase[tk] = c0 * fx0;
        }
    }

    auto getSlippageFrac = [&](const std::string& tk, size_t idx) {
        auto bit = data.barsByTicker.find(tk);
        if (bit == data.barsByTicker.end()) return cfg.slippageBps / 10000.0;
        double dvol = trailingAvgDollarVol(bit->second, idx, 20);
        double bps = (dvol < cfg.smallCapAvgDollarVol) ? cfg.smallCapSlippageBps : cfg.slippageBps;
        return std::max(0.0, bps) / 10000.0;
    };

    auto closePositionNow = [&](const std::string& tk,
                                int64_t dateTs,
                                double rawExitNative,
                                double slipFrac,
                                const std::string& reason) {
        auto pit = positions.find(tk);
        if (pit == positions.end()) return;
        const OpenPos pos = pit->second;

        double fx = isCadTicker(tk) ? 1.0 : lookupFxAt(data.fxBars, dateTs, cfg.fallbackUsdCad);
        double fillNative = rawExitNative * (1.0 - slipFrac);
        double grossProceedsCad = pos.qty * rawExitNative * fx;
        double netProceedsCad = pos.qty * fillNative * fx;
        double exitFeeCad = std::max(0.0, grossProceedsCad - netProceedsCad);

        cashCad += netProceedsCad;
        totalNotionalCad += netProceedsCad;

        ClosedTrade tr;
        tr.ticker = tk;
        tr.entryDate = pos.openedAt;
        tr.exitDate = dateTs;
        tr.qty = pos.qty;
        tr.entryPriceNative = pos.entryPriceNative;
        tr.exitPriceNative = fillNative;
        tr.entryFx = pos.entryFx;
        tr.exitFx = fx;
        tr.entryCostCad = pos.entryCostCad;
        tr.exitProceedsCad = netProceedsCad;
        tr.feesCad = pos.entryFeeCad + exitFeeCad;
        tr.netPnlCad = netProceedsCad - pos.entryCostCad;
        tr.grossPnlCad = tr.netPnlCad + tr.feesCad;
        tr.returnPct = (pos.entryCostCad > 0.0) ? (tr.netPnlCad / pos.entryCostCad) : 0.0;
        tr.holdDays = std::max(0.0, static_cast<double>(dateTs - pos.openedAt) / 86400.0);
        tr.exitReason = reason;
        tr.entryScore = pos.entryScore;
        result.trades.push_back(std::move(tr));

        positions.erase(pit);
    };

    auto openPositionNow = [&](const PendingEntry& entry,
                               int64_t dateTs,
                               double rawEntryNative,
                               size_t barIdx) {
        if (positions.count(entry.ticker)) return false;
        if (cfg.guardrails.maxOpenPositions > 0 &&
            static_cast<int>(positions.size()) >= cfg.guardrails.maxOpenPositions) {
            return false;
        }
        double fx = isCadTicker(entry.ticker) ? 1.0 : lookupFxAt(data.fxBars, dateTs, cfg.fallbackUsdCad);
        double slipFrac = getSlippageFrac(entry.ticker, barIdx);
        double fillNative = rawEntryNative * (1.0 + slipFrac);
        double fillCad = fillNative * fx;
        if (fillCad <= 0.0) return false;

        double budgetCad = std::min(entry.dollarsCad, cashCad);
        double qty = cfg.wholeShares ? std::floor(budgetCad / fillCad) : (budgetCad / fillCad);
        if (qty <= 0.0 || (cfg.wholeShares && qty < 1.0)) return false;

        double totalCostCad = qty * fillCad;
        if (totalCostCad > cashCad + 1e-9) return false;
        double grossCostCad = qty * rawEntryNative * fx;
        double entryFeeCad = std::max(0.0, totalCostCad - grossCostCad);

        cashCad -= totalCostCad;
        totalNotionalCad += totalCostCad;

        auto [stopPx, targetPx] = aggregateStopTarget(entry.algoResults, fillNative);

        OpenPos pos;
        pos.ticker = entry.ticker;
        pos.openedAt = dateTs;
        pos.qty = qty;
        pos.entryPriceNative = fillNative;
        pos.entryFx = fx;
        pos.entryFeeCad = entryFeeCad;
        pos.entryCostCad = totalCostCad;
        pos.stopNative = stopPx;
        pos.targetNative = targetPx;
        pos.entryScore = entry.score;
        pos.openedToday = true;
        positions[entry.ticker] = pos;
        return true;
    };

    auto computeEquityNow = [&](int64_t dateTs) {
        double eq = cashCad;
        for (const auto& [tk, pos] : positions) {
            auto bit = data.barsByTicker.find(tk);
            auto iit = data.indexByTickerDate.find(tk);
            double px = lastKnownCloseNative.count(tk) ? lastKnownCloseNative[tk] : pos.entryPriceNative;
            if (bit != data.barsByTicker.end() && iit != data.indexByTickerDate.end()) {
                auto dit = iit->second.find(dateTs);
                if (dit != iit->second.end()) {
                    px = bit->second[dit->second].c;
                }
            }
            double fx = isCadTicker(tk) ? 1.0 : lookupFxAt(data.fxBars, dateTs, cfg.fallbackUsdCad);
            eq += pos.qty * px * fx;
        }
        return eq;
    };

    for (size_t di = 0; di < dates.size(); ++di) {
        const int64_t d = dates[di];
        int buysToday = 0;

        for (auto& [_, pos] : positions) {
            pos.openedToday = false;
        }

        // Update last known closes for tickers trading today.
        for (const auto& [tk, bars] : data.barsByTicker) {
            auto iit = data.indexByTickerDate.find(tk);
            if (iit == data.indexByTickerDate.end()) continue;
            auto dit = iit->second.find(d);
            if (dit != iit->second.end()) {
                lastKnownCloseNative[tk] = bars[dit->second].c;
            }
        }

        // 1. Execute queued exits and entries at today's open (NextOpen mode).
        if (cfg.fillMode == FillMode::NextOpen) {
            for (const auto& ex : pendingExits) {
                auto bit = data.barsByTicker.find(ex.ticker);
                auto iit = data.indexByTickerDate.find(ex.ticker);
                if (bit == data.barsByTicker.end() || iit == data.indexByTickerDate.end()) continue;
                auto dit = iit->second.find(d);
                if (dit == iit->second.end()) continue;
                const auto& bar = bit->second[dit->second];
                double slip = getSlippageFrac(ex.ticker, dit->second);
                closePositionNow(ex.ticker, d, bar.o, slip, ex.reason);
            }
            pendingExits.clear();

            for (const auto& en : pendingEntries) {
                auto bit = data.barsByTicker.find(en.ticker);
                auto iit = data.indexByTickerDate.find(en.ticker);
                if (bit == data.barsByTicker.end() || iit == data.indexByTickerDate.end()) continue;
                auto dit = iit->second.find(d);
                if (dit == iit->second.end()) continue;
                const auto& bar = bit->second[dit->second];
                if (openPositionNow(en, d, bar.o, dit->second)) {
                    ++buysToday;
                }
            }
            pendingEntries.clear();
        }

        // 2. Check intraday stop-loss and take-profit hits on today's OHLC bar.
        std::vector<std::tuple<std::string, double, double, std::string>> hitExits;
        for (const auto& [tk, pos] : positions) {
            auto bit = data.barsByTicker.find(tk);
            auto iit = data.indexByTickerDate.find(tk);
            if (bit == data.barsByTicker.end() || iit == data.indexByTickerDate.end()) continue;
            auto dit = iit->second.find(d);
            if (dit == iit->second.end()) continue;
            const auto& bar = bit->second[dit->second];
            double slip = getSlippageFrac(tk, dit->second);

            // Gap check only for positions held overnight.
            if (!pos.openedToday) {
                if (pos.stopNative > 0.0 && bar.o <= pos.stopNative) {
                    hitExits.emplace_back(tk, bar.o, slip, "stop");
                    continue;
                }
                if (pos.targetNative > 0.0 && bar.o >= pos.targetNative) {
                    hitExits.emplace_back(tk, bar.o, slip, "target");
                    continue;
                }
            }

            const bool stopHit = (pos.stopNative > 0.0 && bar.l <= pos.stopNative);
            const bool targetHit = (pos.targetNative > 0.0 && bar.h >= pos.targetNative);
            if (stopHit && targetHit) {
                if (cfg.tieBreak == TieBreakMode::StopFirst) {
                    hitExits.emplace_back(tk, pos.stopNative, slip, "stop");
                } else {
                    hitExits.emplace_back(tk, pos.targetNative, slip, "target");
                }
            } else if (stopHit) {
                hitExits.emplace_back(tk, pos.stopNative, slip, "stop");
            } else if (targetHit) {
                hitExits.emplace_back(tk, pos.targetNative, slip, "target");
            }
        }
        for (const auto& [tk, px, slip, reason] : hitExits) {
            closePositionNow(tk, d, px, slip, reason);
        }

        // 3. Combine R signals at close of day d.
        std::vector<CombinedSignal> signals;
        std::map<std::string, std::vector<AlgoResult>> rawByTicker;
        auto tenIt = tensor.byDateTicker.find(d);
        if (tenIt != tensor.byDateTicker.end()) {
            for (const auto& [tk, resVec] : tenIt->second) {
                std::string prev = prevVerdict.count(tk) ? prevVerdict[tk] : "HOLD";
                auto combined = combiner.combine(tk, resVec, weights, prev);
                prevVerdict[tk] = combined.verdict;
                rawByTicker[tk] = resVec;
                signals.push_back(std::move(combined));
            }
        }

        // 4. Plan max-hold and signal-reversal exits using real RiskGuardrails.
        std::vector<PositionRecord> openRecs;
        openRecs.reserve(positions.size());
        for (const auto& [tk, pos] : positions) {
            PositionRecord pr;
            pr.ticker = tk;
            pr.qty = pos.qty;
            pr.openedAt = pos.openedAt;
            pr.status = "open";
            openRecs.push_back(std::move(pr));
        }

        auto maxHoldExits = guardrails.planMaxHoldExits(openRecs, d);
        std::set<std::string> queuedExitTickers;
        for (const auto& ex : maxHoldExits) {
            queuedExitTickers.insert(ex.ticker);
            if (cfg.fillMode == FillMode::SameClose) {
                auto bit = data.barsByTicker.find(ex.ticker);
                auto iit = data.indexByTickerDate.find(ex.ticker);
                if (bit != data.barsByTicker.end() && iit != data.indexByTickerDate.end()) {
                    auto dit = iit->second.find(d);
                    if (dit != iit->second.end()) {
                        closePositionNow(ex.ticker, d, bit->second[dit->second].c,
                                         getSlippageFrac(ex.ticker, dit->second), "max_hold");
                    }
                }
            } else {
                pendingExits.push_back({ex.ticker, "max_hold"});
            }
        }

        for (const auto& sig : signals) {
            auto pit = positions.find(sig.ticker);
            if (pit == positions.end() || queuedExitTickers.count(sig.ticker)) continue;
            PositionRecord pr;
            pr.ticker = sig.ticker;
            pr.openedAt = pit->second.openedAt;
            pr.status = "open";
            if (!guardrails.meetsMinHold(pr, d)) continue;

            if (sig.verdict == "SELL" || sig.verdict == "STRONG_SELL" ||
                sig.score < cfg.combiner.buyExitThreshold) {
                queuedExitTickers.insert(sig.ticker);
                if (cfg.fillMode == FillMode::SameClose) {
                    auto bit = data.barsByTicker.find(sig.ticker);
                    auto iit = data.indexByTickerDate.find(sig.ticker);
                    if (bit != data.barsByTicker.end() && iit != data.indexByTickerDate.end()) {
                        auto dit = iit->second.find(d);
                        if (dit != iit->second.end()) {
                            closePositionNow(sig.ticker, d, bit->second[dit->second].c,
                                             getSlippageFrac(sig.ticker, dit->second), "signal_reversal");
                        }
                    }
                } else {
                    pendingExits.push_back({sig.ticker, "signal_reversal"});
                }
            }
        }

        // 5. Plan new entries using real RiskGuardrails.
        openRecs.clear();
        for (const auto& [tk, pos] : positions) {
            PositionRecord pr;
            pr.ticker = tk;
            pr.qty = pos.qty;
            pr.openedAt = pos.openedAt;
            pr.status = "open";
            openRecs.push_back(std::move(pr));
        }

        LedgerState ledger;
        ledger.cashAvailable = cashCad;
        ledger.equityTotal = computeEquityNow(d);

        auto entryOrders = guardrails.planEntries(signals, ledger, openRecs, buysToday);
        std::map<std::string, double> scoreByTicker;
        for (const auto& s : signals) scoreByTicker[s.ticker] = s.score;

        for (const auto& ord : entryOrders) {
            PendingEntry pe;
            pe.ticker = ord.ticker;
            pe.dollarsCad = ord.dollars;
            pe.score = scoreByTicker[ord.ticker];
            pe.algoResults = rawByTicker[ord.ticker];

            if (cfg.fillMode == FillMode::SameClose) {
                auto bit = data.barsByTicker.find(ord.ticker);
                auto iit = data.indexByTickerDate.find(ord.ticker);
                if (bit != data.barsByTicker.end() && iit != data.indexByTickerDate.end()) {
                    auto dit = iit->second.find(d);
                    if (dit != iit->second.end()) {
                        if (openPositionNow(pe, d, bit->second[dit->second].c, dit->second)) {
                            ++buysToday;
                        }
                    }
                }
            } else {
                pendingEntries.push_back(std::move(pe));
            }
        }

        // 6. Mark-to-market equity & benchmarks.
        double eq = computeEquityNow(d);
        if (eq > peakEquity) peakEquity = eq;
        double dd = (peakEquity > 0.0) ? ((eq - peakEquity) / peakEquity) : 0.0;

        double spyEq = cfg.startingCash;
        double spyPx = lookupCloseAt(data.benchmarkBars, d);
        if (spyPx > 0.0) {
            double spyFx = isCadTicker(cfg.benchmarkTicker)
                               ? 1.0
                               : lookupFxAt(data.fxBars, d, cfg.fallbackUsdCad);
            double spyCad = spyPx * spyFx;
            if (spyBase <= 0.0) spyBase = spyCad;
            if (spyBase > 0.0) spyEq = cfg.startingCash * (spyCad / spyBase);
        }

        double ewSum = 0.0;
        int ewCount = 0;
        for (const auto& [tk, baseCad] : ewBase) {
            if (baseCad <= 0.0) continue;
            auto bit = data.barsByTicker.find(tk);
            if (bit == data.barsByTicker.end()) continue;
            double px = lookupCloseAt(bit->second, d);
            if (px <= 0.0) continue;
            double fx = isCadTicker(tk) ? 1.0 : lookupFxAt(data.fxBars, d, cfg.fallbackUsdCad);
            ewSum += (px * fx) / baseCad;
            ++ewCount;
        }
        double ewEq = (ewCount > 0) ? (cfg.startingCash * (ewSum / ewCount)) : cfg.startingCash;

        EquityPoint pt;
        pt.t = d;
        pt.date = BacktestMetrics::formatDateUtc(d);
        pt.equity = eq;
        pt.cash = cashCad;
        pt.drawdown = dd;
        pt.cumulativeProfit = eq - cfg.startingCash;
        pt.openPositions = static_cast<int>(positions.size());
        pt.benchmarkEquity = spyEq;
        pt.equalWeightEquity = ewEq;
        result.equityCurve.push_back(std::move(pt));
    }

    // Close any remaining positions at last known price for clean reconciliation.
    if (!dates.empty() && !positions.empty()) {
        int64_t lastD = dates.back();
        std::vector<std::string> openKeys;
        for (const auto& [tk, _] : positions) openKeys.push_back(tk);
        for (const auto& tk : openKeys) {
            double px = lastKnownCloseNative.count(tk) ? lastKnownCloseNative[tk]
                                                       : positions[tk].entryPriceNative;
            closePositionNow(tk, lastD, px, 0.0, "eod_mark");
        }
    }

    double endingFx = lookupFxAt(data.fxBars, dates.back(), cfg.fallbackUsdCad);
    result.metrics = BacktestMetrics::computePortfolioMetrics(
        result.equityCurve, result.trades, cfg.startingCash, totalNotionalCad, endingFx);
    result.spyBenchmark = BacktestMetrics::computeBenchmarkMetrics(
        cfg.benchmarkTicker.empty() ? "SPY" : cfg.benchmarkTicker,
        result.equityCurve, true, cfg.startingCash, result.metrics);
    result.ewBenchmark = BacktestMetrics::computeBenchmarkMetrics(
        "Equal-Weight", result.equityCurve, false, cfg.startingCash, result.metrics);
    result.capitalScenarios = BacktestMetrics::buildCapitalScenarios(result.metrics);

    return result;
}

BacktestReport BacktestEngine::runFullReport(const BacktestBarMap& data,
                                             const SignalTensor& tensor,
                                             const BacktestConfig& cfg) {
    BacktestReport report;
    report.fillModeStr = (cfg.fillMode == FillMode::NextOpen) ? "open" : "close";
    report.tieBreakStr = (cfg.tieBreak == TieBreakMode::StopFirst) ? "stop" : "target";
    report.wholeShares = cfg.wholeShares;
    report.slippageBps = cfg.slippageBps;
    report.smallCapSlippageBps = cfg.smallCapSlippageBps;
    report.tickerCount = static_cast<int>(data.barsByTicker.size());
    report.usedFallbackFx = data.usedFallbackFx;
    report.fxUsdCadUsed = lookupFxAt(
        data.fxBars, tensor.dates.empty() ? cfg.toUnix : tensor.dates.back(), cfg.fallbackUsdCad);

    // Count missing ticker-date cells across evaluation window.
    int missing = 0;
    for (int64_t d : tensor.dates) {
        if ((cfg.fromUnix > 0 && d < cfg.fromUnix) || (cfg.toUnix > 0 && d > cfg.toUnix)) continue;
        for (const auto& [tk, _] : data.barsByTicker) {
            auto iit = data.indexByTickerDate.find(tk);
            if (iit == data.indexByTickerDate.end() || !iit->second.count(d)) {
                ++missing;
            }
        }
    }
    report.missingBarsCount = missing;

    report.primary = run(data, tensor, cfg);
    if (!report.primary.equityCurve.empty()) {
        report.fromDate = report.primary.equityCurve.front().date;
        report.toDate = report.primary.equityCurve.back().date;
    } else {
        report.fromDate = BacktestMetrics::formatDateUtc(cfg.fromUnix);
        report.toDate = BacktestMetrics::formatDateUtc(cfg.toUnix);
    }

    report.perAlgoIc = BacktestMetrics::computePerAlgoIc(
        data, tensor, {1, 2, 3, 5}, cfg.combiner.buyEnterThreshold);

    // A/B comparison: v2_range_reversion.R disabled vs enabled.
    if (cfg.runAbV2) {
        report.hasAbV2 = true;
        std::map<std::string, double> offMap{{"v2_range_reversion.R", 0.0}};
        double v2Weight = 0.50;
        for (const auto& a : tensor.algos) {
            if (a.id == "v2_range_reversion.R" && a.weight > 0.0) v2Weight = a.weight;
        }
        std::map<std::string, double> onMap{{"v2_range_reversion.R", v2Weight}};

        auto resOff = run(data, tensor, cfg, offMap);
        auto resOn = run(data, tensor, cfg, onMap);

        report.abBaseline.label = "Baseline (v2 OFF)";
        report.abBaseline.netProfitDollars = resOff.metrics.netProfitDollars;
        report.abBaseline.totalReturn = resOff.metrics.totalReturn;
        report.abBaseline.cagr = resOff.metrics.cagr;
        report.abBaseline.sharpe = resOff.metrics.sharpe;
        report.abBaseline.maxDrawdown = resOff.metrics.maxDrawdown;
        report.abBaseline.winRate = resOff.metrics.winRate;
        report.abBaseline.tradeCount = resOff.metrics.tradeCount;

        report.abWithV2.label = "Treatment (v2 ON)";
        report.abWithV2.droppedAlgo = "";
        report.abWithV2.netProfitDollars = resOn.metrics.netProfitDollars;
        report.abWithV2.deltaProfitDollars = resOn.metrics.netProfitDollars - resOff.metrics.netProfitDollars;
        report.abWithV2.totalReturn = resOn.metrics.totalReturn;
        report.abWithV2.cagr = resOn.metrics.cagr;
        report.abWithV2.sharpe = resOn.metrics.sharpe;
        report.abWithV2.deltaSharpe = resOn.metrics.sharpe - resOff.metrics.sharpe;
        report.abWithV2.maxDrawdown = resOn.metrics.maxDrawdown;
        report.abWithV2.deltaMaxDrawdown = resOn.metrics.maxDrawdown - resOff.metrics.maxDrawdown;
        report.abWithV2.winRate = resOn.metrics.winRate;
        report.abWithV2.tradeCount = resOn.metrics.tradeCount;
    }

    // Leave-one-out ablation across enabled algos.
    if (cfg.runAblation) {
        const auto& baseM = report.primary.metrics;
        for (const auto& a : tensor.algos) {
            if (!a.enabled) continue;
            std::map<std::string, double> drop{{a.id, 0.0}};
            auto res = run(data, tensor, cfg, drop);
            AblationEntry e;
            e.label = "Without " + a.id;
            e.droppedAlgo = a.id;
            e.netProfitDollars = res.metrics.netProfitDollars;
            e.deltaProfitDollars = res.metrics.netProfitDollars - baseM.netProfitDollars;
            e.totalReturn = res.metrics.totalReturn;
            e.cagr = res.metrics.cagr;
            e.sharpe = res.metrics.sharpe;
            e.deltaSharpe = res.metrics.sharpe - baseM.sharpe;
            e.maxDrawdown = res.metrics.maxDrawdown;
            e.deltaMaxDrawdown = res.metrics.maxDrawdown - baseM.maxDrawdown;
            e.winRate = res.metrics.winRate;
            e.tradeCount = res.metrics.tradeCount;
            report.ablation.push_back(std::move(e));
        }
        std::sort(report.ablation.begin(), report.ablation.end(),
                  [](const AblationEntry& a, const AblationEntry& b) {
                      return a.deltaProfitDollars > b.deltaProfitDollars;
                  });
    }

    // Parameter sweep over min_gkyz_vol, buy_enter_threshold, max_open_positions.
    if (cfg.runSweep) {
        const std::vector<double> vols = {0.0, 0.012, 0.018};
        const std::vector<double> enters = {22.0, 30.0, 35.0, 42.0};
        const std::vector<int> maxPos = {4, 6, 8};

        for (double v : vols) {
            for (double th : enters) {
                for (int mp : maxPos) {
                    BacktestConfig scfg = cfg;
                    scfg.combiner.minGkyzVol = v;
                    scfg.guardrails.minGkyzVol = v;
                    scfg.combiner.buyEnterThreshold = th;
                    scfg.guardrails.maxOpenPositions = mp;
                    auto res = run(data, tensor, scfg);

                    SweepEntry se;
                    se.minGkyzVol = v;
                    se.buyEnterThreshold = th;
                    se.maxOpenPositions = mp;
                    se.netProfitDollars = res.metrics.netProfitDollars;
                    se.totalReturn = res.metrics.totalReturn;
                    se.sharpe = res.metrics.sharpe;
                    se.maxDrawdown = res.metrics.maxDrawdown;
                    se.winRate = res.metrics.winRate;
                    se.tradeCount = res.metrics.tradeCount;
                    report.sweep.push_back(se);
                }
            }
        }
        std::sort(report.sweep.begin(), report.sweep.end(),
                  [](const SweepEntry& a, const SweepEntry& b) {
                      if (std::abs(a.sharpe - b.sharpe) > 1e-6) return a.sharpe > b.sharpe;
                      return a.netProfitDollars > b.netProfitDollars;
                  });
    }

    // Rolling walk-forward train/test split.
    if (cfg.runWalkForward && tensor.dates.size() >= static_cast<size_t>(cfg.wfTrainDays + cfg.wfTestDays)) {
        report.hasWalkForward = true;
        std::vector<int64_t> dates;
        for (int64_t d : tensor.dates) {
            if ((cfg.fromUnix <= 0 || d >= cfg.fromUnix) && (cfg.toUnix > 0 ? d <= cfg.toUnix : true)) {
                dates.push_back(d);
            }
        }

        const size_t trainLen = static_cast<size_t>(std::max(20, cfg.wfTrainDays));
        const size_t testLen = static_cast<size_t>(std::max(10, cfg.wfTestDays));
        double oosEquity = cfg.startingCash;
        std::vector<EquityPoint> stitchedCurve;
        std::vector<ClosedTrade> stitchedTrades;
        int foldIdx = 0;

        for (size_t start = 0; start + trainLen + testLen <= dates.size(); start += testLen) {
            int64_t trFrom = dates[start];
            int64_t trTo = dates[start + trainLen - 1];
            int64_t teFrom = dates[start + trainLen];
            int64_t teTo = dates[start + trainLen + testLen - 1];

            // Tune threshold & min_gkyz_vol strictly on train window.
            double bestSharpe = -1e9;
            double bestTh = cfg.combiner.buyEnterThreshold;
            double bestVol = cfg.combiner.minGkyzVol;
            double bestTrainProfit = 0.0;

            for (double th : {25.0, 35.0, 45.0}) {
                for (double v : {0.0, 0.014}) {
                    BacktestConfig tcfg = cfg;
                    tcfg.combiner.buyEnterThreshold = th;
                    tcfg.combiner.minGkyzVol = v;
                    tcfg.guardrails.minGkyzVol = v;
                    auto trRes = run(data, tensor, tcfg, {}, trFrom, trTo);
                    if (trRes.metrics.sharpe > bestSharpe) {
                        bestSharpe = trRes.metrics.sharpe;
                        bestTh = th;
                        bestVol = v;
                        bestTrainProfit = trRes.metrics.netProfitDollars;
                    }
                }
            }

            // Evaluate chosen params strictly out-of-sample on test window.
            BacktestConfig teCfg = cfg;
            teCfg.startingCash = oosEquity;
            teCfg.combiner.buyEnterThreshold = bestTh;
            teCfg.combiner.minGkyzVol = bestVol;
            teCfg.guardrails.minGkyzVol = bestVol;
            auto teRes = run(data, tensor, teCfg, {}, teFrom, teTo);
            oosEquity = teRes.metrics.endingEquity;

            for (const auto& pt : teRes.equityCurve) stitchedCurve.push_back(pt);
            for (const auto& tr : teRes.trades) stitchedTrades.push_back(tr);

            WalkForwardFold fold;
            fold.foldIndex = ++foldIdx;
            fold.trainFrom = BacktestMetrics::formatDateUtc(trFrom);
            fold.trainTo = BacktestMetrics::formatDateUtc(trTo);
            fold.testFrom = BacktestMetrics::formatDateUtc(teFrom);
            fold.testTo = BacktestMetrics::formatDateUtc(teTo);
            fold.chosenBuyThreshold = bestTh;
            fold.chosenMinGkyzVol = bestVol;
            fold.trainNetProfit = bestTrainProfit;
            fold.trainSharpe = bestSharpe;
            fold.testNetProfit = teRes.metrics.netProfitDollars;
            fold.testReturn = teRes.metrics.totalReturn;
            fold.testSharpe = teRes.metrics.sharpe;
            fold.testMaxDrawdown = teRes.metrics.maxDrawdown;
            fold.testTrades = teRes.metrics.tradeCount;
            report.walkForwardFolds.push_back(std::move(fold));
        }

        report.walkForwardOosMetrics = BacktestMetrics::computePortfolioMetrics(
            stitchedCurve, stitchedTrades, cfg.startingCash, 0.0, report.fxUsdCadUsed);
    }

    return report;
}

}  // namespace quantariat