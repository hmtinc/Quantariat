#include "backtest/BacktestReportWriter.hpp"

#include "backtest/BacktestMetrics.hpp"
#include "core/Json.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <stdexcept>

namespace quantariat {
namespace {

std::string fmtSignedMoney(double v, const char* prefix = "$") {
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(2);
    if (v >= 0.0) oss << "+" << prefix << v;
    else oss << "-" << prefix << std::abs(v);
    return oss.str();
}

std::string fmtMoney(double v, const char* prefix = "$") {
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(2) << prefix << v;
    return oss.str();
}

std::string fmtSignedPct(double frac) {
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(2);
    double pct = frac * 100.0;
    if (pct >= 0.0) oss << "+" << pct << "%";
    else oss << pct << "%";
    return oss.str();
}

std::string fmtPct(double frac) {
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(2) << (frac * 100.0) << "%";
    return oss.str();
}

std::string htmlEscape(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        if (c == '&') out += "&amp;";
        else if (c == '<') out += "&lt;";
        else if (c == '>') out += "&gt;";
        else if (c == '"') out += "&quot;";
        else out += c;
    }
    return out;
}

std::string buildEquitySvg(const std::vector<EquityPoint>& curve) {
    if (curve.size() < 2) {
        return "<div class='muted'>Not enough data points to render chart.</div>";
    }
    const double W = 920.0, H = 260.0, padL = 68.0, padR = 20.0, padT = 18.0, padB = 34.0;
    const double plotW = W - padL - padR;
    const double plotH = H - padT - padB;

    double minV = curve.front().equity;
    double maxV = curve.front().equity;
    for (const auto& pt : curve) {
        minV = std::min({minV, pt.equity, pt.benchmarkEquity, pt.equalWeightEquity});
        maxV = std::max({maxV, pt.equity, pt.benchmarkEquity, pt.equalWeightEquity});
    }
    if (maxV - minV < 1.0) {
        minV -= 50.0;
        maxV += 50.0;
    }
    const double padY = (maxV - minV) * 0.08;
    minV -= padY;
    maxV += padY;

    auto xAt = [&](size_t i) {
        return padL + (plotW * static_cast<double>(i)) / static_cast<double>(curve.size() - 1);
    };
    auto yAt = [&](double v) {
        return padT + plotH * (1.0 - (v - minV) / (maxV - minV));
    };

    auto polyline = [&](auto getter) {
        std::ostringstream p;
        p << std::fixed << std::setprecision(1);
        for (size_t i = 0; i < curve.size(); ++i) {
            if (i > 0) p << " ";
            p << xAt(i) << "," << yAt(getter(curve[i]));
        }
        return p.str();
    };

    std::ostringstream svg;
    svg << "<svg viewBox='0 0 " << W << " " << H << "' width='100%' height='260' "
        << "xmlns='http://www.w3.org/2000/svg' style='background:#fff;border:1px solid #e5e5e5;border-radius:6px'>\n";

    // Horizontal gridlines
    for (int g = 0; g <= 4; ++g) {
        double v = minV + (maxV - minV) * (static_cast<double>(g) / 4.0);
        double y = yAt(v);
        svg << "<line x1='" << padL << "' y1='" << y << "' x2='" << (W - padR) << "' y2='" << y
            << "' stroke='#eeeeee' stroke-width='1'/>\n";
        svg << "<text x='" << (padL - 8) << "' y='" << (y + 4)
            << "' font-size='11' fill='#666' text-anchor='end' font-family='ui-monospace,monospace'>"
            << "$" << static_cast<int>(std::round(v)) << "</text>\n";
    }

    // Equal-weight & Benchmark lines
    svg << "<polyline fill='none' stroke='#bdbdbd' stroke-width='1.5' stroke-dasharray='4,3' points='"
        << polyline([](const EquityPoint& pt) { return pt.equalWeightEquity; }) << "'/>\n";
    svg << "<polyline fill='none' stroke='#757575' stroke-width='1.6' points='"
        << polyline([](const EquityPoint& pt) { return pt.benchmarkEquity; }) << "'/>\n";
    // Strategy equity curve
    svg << "<polyline fill='none' stroke='#111111' stroke-width='2.4' points='"
        << polyline([](const EquityPoint& pt) { return pt.equity; }) << "'/>\n";

    // Date labels
    svg << "<text x='" << padL << "' y='" << (H - 10)
        << "' font-size='11' fill='#666' font-family='ui-monospace,monospace'>"
        << htmlEscape(curve.front().date) << "</text>\n";
    svg << "<text x='" << (W - padR) << "' y='" << (H - 10)
        << "' font-size='11' fill='#666' text-anchor='end' font-family='ui-monospace,monospace'>"
        << htmlEscape(curve.back().date) << "</text>\n";

    // Legend
    svg << "<text x='" << (padL + 10) << "' y='" << (padT + 12)
        << "' font-size='11' fill='#111' font-family='ui-sans-serif,sans-serif'>"
        << "&#9644; Strategy &nbsp;&nbsp; <tspan fill='#757575'>&#9644; Benchmark</tspan> &nbsp;&nbsp; "
        << "<tspan fill='#9e9e9e'>- - Equal-Weight</tspan></text>\n";
    svg << "</svg>\n";
    return svg.str();
}

}  // namespace

std::string BacktestReportWriter::formatCliSummary(const BacktestReport& r) {
    const auto& m = r.primary.metrics;
    const double fx = (m.endingFxUsdCad > 0.0) ? m.endingFxUsdCad : 1.38;
    const double netUsd = m.netProfitDollars / fx;

    std::ostringstream oss;
    oss << "\n============================================================\n"
        << "  QUANTARIAT POINT-IN-TIME BACKTEST REPORT\n"
        << "============================================================\n"
        << "  Window:       " << r.fromDate << " -> " << r.toDate
        << " (" << m.tradingDays << " trading days)\n"
        << "  Universe:     " << r.tickerCount << " tickers"
        << " | missing bars: " << r.missingBarsCount << "\n"
        << "  Execution:    fill=" << r.fillModeStr
        << " | tie_break=" << r.tieBreakStr
        << " | sizing=" << (r.wholeShares ? "whole-shares" : "fractional")
        << " | slippage=" << std::fixed << std::setprecision(1) << r.slippageBps
        << "/" << r.smallCapSlippageBps << " bps\n"
        << "  FX (USD/CAD): " << std::setprecision(4) << fx
        << (r.usedFallbackFx ? " (fallback)" : " (historical CAD=X)") << "\n\n";

    oss << "--- ESTIMATED PROFIT (WHAT PROFIT COULD BE) ---\n"
        << "  Starting Capital:     " << fmtMoney(m.startingEquity) << " CAD\n"
        << "  Ending Equity:        " << fmtMoney(m.endingEquity) << " CAD\n"
        << "  Gross Profit:         " << fmtSignedMoney(m.grossProfitDollars) << " CAD\n"
        << "  Slippage & Fees:      -" << fmtMoney(m.totalSlippageFees) << " CAD\n"
        << "  NET PROFIT (CAD):     " << fmtSignedMoney(m.netProfitDollars)
        << " CAD  (" << fmtSignedPct(m.totalReturn) << ")\n"
        << "  NET PROFIT (USD eq.): " << fmtSignedMoney(netUsd, "US$") << "\n"
        << "  Avg Weekly Profit:    " << fmtSignedMoney(m.avgWeeklyProfitDollars) << " CAD/wk\n"
        << "  Avg Monthly Profit:   " << fmtSignedMoney(m.avgMonthlyProfitDollars) << " CAD/mo\n"
        << "  Annualized Profit:    " << fmtSignedMoney(m.annualizedProfitDollars) << " CAD/yr"
        << "  (CAGR: " << fmtSignedPct(m.cagr) << ")\n\n";

    oss << "--- RISK & TRADE QUALITY ---\n"
        << std::setprecision(2)
        << "  Sharpe / Sortino:     " << m.sharpe << " / " << m.sortino
        << "  | Calmar: " << m.calmar << "\n"
        << "  Max Drawdown:         " << fmtPct(m.maxDrawdown)
        << " (" << fmtMoney(m.maxDrawdownDollars) << " CAD)"
        << " | duration: " << m.maxDrawdownDurationDays << " days\n"
        << "  Trades:               " << m.tradeCount
        << " (" << m.winningTrades << "W / " << m.losingTrades << "L)"
        << " | Win Rate: " << fmtPct(m.winRate)
        << " | Profit Factor: " << m.profitFactor << "\n"
        << "  Avg Trade P&L:        " << fmtSignedMoney(m.avgTradeProfitDollars)
        << " (Avg Win " << fmtSignedMoney(m.avgWinDollars)
        << " / Avg Loss " << fmtSignedMoney(m.avgLossDollars) << ")\n"
        << "  Best / Worst Trade:   " << fmtSignedMoney(m.bestTradeProfitDollars)
        << " / " << fmtSignedMoney(m.worstTradeProfitDollars) << "\n"
        << "  Best / Worst Day:     " << fmtSignedMoney(m.bestDayProfitDollars)
        << " / " << fmtSignedMoney(m.worstDayProfitDollars) << "\n"
        << "  Avg Hold / Turnover:  " << m.avgHoldDays << " days | "
        << m.turnover << "x\n\n";

    oss << "--- PROFIT VS. BENCHMARKS ---\n"
        << "  " << r.primary.spyBenchmark.name << ":        "
        << fmtSignedMoney(r.primary.spyBenchmark.netProfitDollars)
        << " (" << fmtSignedPct(r.primary.spyBenchmark.totalReturn) << ")"
        << " | Strategy Excess: " << fmtSignedMoney(r.primary.spyBenchmark.excessProfitDollars)
        << " (" << fmtSignedPct(r.primary.spyBenchmark.excessReturn) << ")\n"
        << "  Equal-Weight: "
        << fmtSignedMoney(r.primary.ewBenchmark.netProfitDollars)
        << " (" << fmtSignedPct(r.primary.ewBenchmark.totalReturn) << ")"
        << " | Strategy Excess: " << fmtSignedMoney(r.primary.ewBenchmark.excessProfitDollars)
        << " (" << fmtSignedPct(r.primary.ewBenchmark.excessReturn) << ")\n\n";

    if (!r.primary.capitalScenarios.empty()) {
        oss << "--- WHAT-IF PROFIT BY STARTING CAPITAL (CAD) ---\n"
            << "  Capital       Ending Equity     Net Profit     Est. / Month    Max Drawdown\n";
        for (const auto& sc : r.primary.capitalScenarios) {
            oss << "  " << std::left << std::setw(12) << fmtMoney(sc.startingCash)
                << "  " << std::setw(16) << fmtMoney(sc.endingEquity)
                << "  " << std::setw(13) << fmtSignedMoney(sc.netProfitDollars)
                << "  " << std::setw(14) << fmtSignedMoney(sc.monthlyProfitDollars)
                << "  " << fmtMoney(sc.maxDrawdownDollars) << "\n";
        }
        oss << "\n";
    }

    if (r.hasAbV2) {
        oss << "--- A/B BENCHMARK: v2_range_reversion.R ---\n"
            << "  Baseline (OFF): " << fmtSignedMoney(r.abBaseline.netProfitDollars)
            << " | Ret " << fmtSignedPct(r.abBaseline.totalReturn)
            << " | Sharpe " << std::setprecision(2) << r.abBaseline.sharpe
            << " | MaxDD " << fmtPct(r.abBaseline.maxDrawdown) << "\n"
            << "  Treatment (ON): " << fmtSignedMoney(r.abWithV2.netProfitDollars)
            << " | Ret " << fmtSignedPct(r.abWithV2.totalReturn)
            << " | Sharpe " << r.abWithV2.sharpe
            << " | MaxDD " << fmtPct(r.abWithV2.maxDrawdown) << "\n"
            << "  Delta (ON-OFF): " << fmtSignedMoney(r.abWithV2.deltaProfitDollars)
            << " | dSharpe " << (r.abWithV2.deltaSharpe >= 0 ? "+" : "") << r.abWithV2.deltaSharpe
            << " | dMaxDD " << fmtSignedPct(r.abWithV2.deltaMaxDrawdown) << "\n\n";
    }

    if (!r.ablation.empty()) {
        oss << "--- LEAVE-ONE-OUT ABLATION (sorted by profit impact when dropped) ---\n";
        for (const auto& a : r.ablation) {
            oss << "  " << std::left << std::setw(32) << a.droppedAlgo
                << " Profit " << std::setw(12) << fmtSignedMoney(a.netProfitDollars)
                << " (d " << std::setw(11) << fmtSignedMoney(a.deltaProfitDollars) << ")"
                << " | Sharpe " << std::setprecision(2) << a.sharpe << "\n";
        }
        oss << "\n";
    }

    if (!r.perAlgoIc.empty()) {
        oss << "--- PER-ALGO SPEARMAN RANK IC (1d / 2d / 3d / 5d) ---\n";
        for (const auto& a : r.perAlgoIc) {
            oss << "  " << std::left << std::setw(28) << a.algoId;
            for (const auto& h : a.horizons) {
                oss << " " << h.horizonDays << "d:" << std::showpos << std::setprecision(3)
                    << h.meanRankIc << std::noshowpos;
            }
            oss << (a.enabled ? "" : " [disabled]") << "\n";
        }
        oss << "\n";
    }

    if (r.hasWalkForward && !r.walkForwardFolds.empty()) {
        oss << "--- WALK-FORWARD OUT-OF-SAMPLE (" << r.walkForwardFolds.size() << " folds) ---\n"
            << "  Stitched OOS Profit: " << fmtSignedMoney(r.walkForwardOosMetrics.netProfitDollars)
            << " (" << fmtSignedPct(r.walkForwardOosMetrics.totalReturn) << ")"
            << " | Sharpe " << std::setprecision(2) << r.walkForwardOosMetrics.sharpe
            << " | MaxDD " << fmtPct(r.walkForwardOosMetrics.maxDrawdown) << "\n\n";
    }

    oss << "  " << r.survivorshipBiasWarning << "\n"
        << "============================================================\n";
    return oss.str();
}

std::string BacktestReportWriter::toJson(const BacktestReport& r) {
    JsonValue root;

    JsonValue meta;
    meta["from"] = r.fromDate;
    meta["to"] = r.toDate;
    meta["fill_mode"] = r.fillModeStr;
    meta["tie_break"] = r.tieBreakStr;
    meta["whole_shares"] = r.wholeShares;
    meta["slippage_bps"] = r.slippageBps;
    meta["small_cap_slippage_bps"] = r.smallCapSlippageBps;
    meta["ticker_count"] = static_cast<int64_t>(r.tickerCount);
    meta["missing_bars_count"] = static_cast<int64_t>(r.missingBarsCount);
    meta["used_fallback_fx"] = r.usedFallbackFx;
    meta["fx_usd_cad"] = r.fxUsdCadUsed;
    meta["survivorship_bias_warning"] = r.survivorshipBiasWarning;
    root["meta"] = std::move(meta);

    auto packMetrics = [](const PortfolioMetrics& m) {
        JsonValue j;
        j["starting_equity_cad"] = m.startingEquity;
        j["ending_equity_cad"] = m.endingEquity;
        j["gross_profit_cad"] = m.grossProfitDollars;
        j["total_slippage_fees_cad"] = m.totalSlippageFees;
        j["net_profit_cad"] = m.netProfitDollars;
        j["net_profit_usd_equiv"] = (m.endingFxUsdCad > 0.0) ? (m.netProfitDollars / m.endingFxUsdCad) : 0.0;
        j["avg_weekly_profit_cad"] = m.avgWeeklyProfitDollars;
        j["avg_monthly_profit_cad"] = m.avgMonthlyProfitDollars;
        j["annualized_profit_cad"] = m.annualizedProfitDollars;
        j["best_day_profit_cad"] = m.bestDayProfitDollars;
        j["worst_day_profit_cad"] = m.worstDayProfitDollars;
        j["best_trade_profit_cad"] = m.bestTradeProfitDollars;
        j["worst_trade_profit_cad"] = m.worstTradeProfitDollars;
        j["avg_trade_profit_cad"] = m.avgTradeProfitDollars;
        j["avg_win_cad"] = m.avgWinDollars;
        j["avg_loss_cad"] = m.avgLossDollars;
        j["total_return"] = m.totalReturn;
        j["cagr"] = m.cagr;
        j["sharpe"] = m.sharpe;
        j["sortino"] = m.sortino;
        j["calmar"] = m.calmar;
        j["max_drawdown"] = m.maxDrawdown;
        j["max_drawdown_cad"] = m.maxDrawdownDollars;
        j["max_drawdown_duration_days"] = static_cast<int64_t>(m.maxDrawdownDurationDays);
        j["trading_days"] = static_cast<int64_t>(m.tradingDays);
        j["trade_count"] = static_cast<int64_t>(m.tradeCount);
        j["winning_trades"] = static_cast<int64_t>(m.winningTrades);
        j["losing_trades"] = static_cast<int64_t>(m.losingTrades);
        j["win_rate"] = m.winRate;
        j["profit_factor"] = m.profitFactor;
        j["avg_hold_days"] = m.avgHoldDays;
        j["turnover"] = m.turnover;
        return j;
    };
    root["portfolio"] = packMetrics(r.primary.metrics);

    auto packBench = [](const BenchmarkMetrics& b) {
        JsonValue j;
        j["name"] = b.name;
        j["starting_equity_cad"] = b.startingEquity;
        j["ending_equity_cad"] = b.endingEquity;
        j["net_profit_cad"] = b.netProfitDollars;
        j["total_return"] = b.totalReturn;
        j["cagr"] = b.cagr;
        j["sharpe"] = b.sharpe;
        j["max_drawdown"] = b.maxDrawdown;
        j["excess_profit_cad"] = b.excessProfitDollars;
        j["excess_return"] = b.excessReturn;
        return j;
    };
    JsonValue bench;
    bench["spy"] = packBench(r.primary.spyBenchmark);
    bench["equal_weight"] = packBench(r.primary.ewBenchmark);
    root["benchmark"] = std::move(bench);

    JsonValue::Array capArr;
    for (const auto& sc : r.primary.capitalScenarios) {
        JsonValue j;
        j["starting_cash_cad"] = sc.startingCash;
        j["ending_equity_cad"] = sc.endingEquity;
        j["net_profit_cad"] = sc.netProfitDollars;
        j["monthly_profit_cad"] = sc.monthlyProfitDollars;
        j["max_drawdown_cad"] = sc.maxDrawdownDollars;
        capArr.push_back(std::move(j));
    }
    root["capital_scenarios"] = std::move(capArr);

    JsonValue::Array eqArr;
    for (const auto& pt : r.primary.equityCurve) {
        JsonValue j;
        j["date"] = pt.date;
        j["equity"] = pt.equity;
        j["cash"] = pt.cash;
        j["cumulative_profit"] = pt.cumulativeProfit;
        j["drawdown"] = pt.drawdown;
        j["open_positions"] = static_cast<int64_t>(pt.openPositions);
        j["spy_equity"] = pt.benchmarkEquity;
        j["ew_equity"] = pt.equalWeightEquity;
        eqArr.push_back(std::move(j));
    }
    root["equity_curve"] = std::move(eqArr);

    JsonValue::Array trArr;
    for (const auto& tr : r.primary.trades) {
        JsonValue j;
        j["ticker"] = tr.ticker;
        j["entry_date"] = BacktestMetrics::formatDateUtc(tr.entryDate);
        j["exit_date"] = BacktestMetrics::formatDateUtc(tr.exitDate);
        j["qty"] = tr.qty;
        j["entry_price"] = tr.entryPriceNative;
        j["exit_price"] = tr.exitPriceNative;
        j["entry_fx"] = tr.entryFx;
        j["exit_fx"] = tr.exitFx;
        j["gross_pnl_cad"] = tr.grossPnlCad;
        j["fees_cad"] = tr.feesCad;
        j["net_pnl_cad"] = tr.netPnlCad;
        j["return_pct"] = tr.returnPct;
        j["hold_days"] = tr.holdDays;
        j["exit_reason"] = tr.exitReason;
        j["entry_score"] = tr.entryScore;
        trArr.push_back(std::move(j));
    }
    root["trades"] = std::move(trArr);

    JsonValue::Array icArr;
    for (const auto& a : r.perAlgoIc) {
        JsonValue j;
        j["algo_id"] = a.algoId;
        j["name"] = a.name;
        j["weight"] = a.weight;
        j["enabled"] = a.enabled;
        JsonValue::Array hArr;
        for (const auto& h : a.horizons) {
            JsonValue hj;
            hj["horizon_days"] = static_cast<int64_t>(h.horizonDays);
            hj["mean_rank_ic"] = h.meanRankIc;
            hj["std_rank_ic"] = h.stdRankIc;
            hj["ir"] = h.ir;
            hj["t_stat"] = h.tStat;
            hj["hit_rate"] = h.hitRate;
            hj["mean_long_return"] = h.meanLongReturn;
            hj["sample_days"] = static_cast<int64_t>(h.sampleDays);
            hArr.push_back(std::move(hj));
        }
        j["horizons"] = std::move(hArr);
        icArr.push_back(std::move(j));
    }
    root["per_algo_ic"] = std::move(icArr);

    if (r.hasAbV2) {
        JsonValue ab;
        auto packAb = [](const AblationEntry& e) {
            JsonValue j;
            j["label"] = e.label;
            j["net_profit_cad"] = e.netProfitDollars;
            j["delta_profit_cad"] = e.deltaProfitDollars;
            j["total_return"] = e.totalReturn;
            j["cagr"] = e.cagr;
            j["sharpe"] = e.sharpe;
            j["delta_sharpe"] = e.deltaSharpe;
            j["max_drawdown"] = e.maxDrawdown;
            j["delta_max_drawdown"] = e.deltaMaxDrawdown;
            j["win_rate"] = e.winRate;
            j["trade_count"] = static_cast<int64_t>(e.tradeCount);
            return j;
        };
        ab["baseline_off"] = packAb(r.abBaseline);
        ab["treatment_on"] = packAb(r.abWithV2);
        root["ab_v2"] = std::move(ab);
    }

    if (!r.ablation.empty()) {
        JsonValue::Array arr;
        for (const auto& e : r.ablation) {
            JsonValue j;
            j["dropped_algo"] = e.droppedAlgo;
            j["net_profit_cad"] = e.netProfitDollars;
            j["delta_profit_cad"] = e.deltaProfitDollars;
            j["sharpe"] = e.sharpe;
            j["delta_sharpe"] = e.deltaSharpe;
            j["max_drawdown"] = e.maxDrawdown;
            j["win_rate"] = e.winRate;
            j["trade_count"] = static_cast<int64_t>(e.tradeCount);
            arr.push_back(std::move(j));
        }
        root["ablation"] = std::move(arr);
    }

    if (!r.sweep.empty()) {
        JsonValue::Array arr;
        for (const auto& s : r.sweep) {
            JsonValue j;
            j["min_gkyz_vol"] = s.minGkyzVol;
            j["buy_enter_threshold"] = s.buyEnterThreshold;
            j["max_open_positions"] = static_cast<int64_t>(s.maxOpenPositions);
            j["net_profit_cad"] = s.netProfitDollars;
            j["total_return"] = s.totalReturn;
            j["sharpe"] = s.sharpe;
            j["max_drawdown"] = s.maxDrawdown;
            j["win_rate"] = s.winRate;
            j["trade_count"] = static_cast<int64_t>(s.tradeCount);
            arr.push_back(std::move(j));
        }
        root["sweep"] = std::move(arr);
    }

    if (r.hasWalkForward) {
        JsonValue wf;
        JsonValue::Array fArr;
        for (const auto& f : r.walkForwardFolds) {
            JsonValue j;
            j["fold"] = static_cast<int64_t>(f.foldIndex);
            j["train_from"] = f.trainFrom;
            j["train_to"] = f.trainTo;
            j["test_from"] = f.testFrom;
            j["test_to"] = f.testTo;
            j["chosen_buy_threshold"] = f.chosenBuyThreshold;
            j["chosen_min_gkyz_vol"] = f.chosenMinGkyzVol;
            j["train_net_profit_cad"] = f.trainNetProfit;
            j["train_sharpe"] = f.trainSharpe;
            j["test_net_profit_cad"] = f.testNetProfit;
            j["test_return"] = f.testReturn;
            j["test_sharpe"] = f.testSharpe;
            j["test_max_drawdown"] = f.testMaxDrawdown;
            j["test_trades"] = static_cast<int64_t>(f.testTrades);
            fArr.push_back(std::move(j));
        }
        wf["folds"] = std::move(fArr);
        wf["stitched_oos"] = packMetrics(r.walkForwardOosMetrics);
        root["walk_forward"] = std::move(wf);
    }

    return root.dump(true);
}

std::string BacktestReportWriter::toHtml(const BacktestReport& r) {
    const auto& m = r.primary.metrics;
    const double fx = (m.endingFxUsdCad > 0.0) ? m.endingFxUsdCad : 1.38;
    const double netUsd = m.netProfitDollars / fx;
    const char* profitClass = (m.netProfitDollars >= 0.0) ? "pos" : "neg";

    std::ostringstream h;
    h << "<!doctype html><html lang='en'><head><meta charset='utf-8'>"
      << "<title>Quantariat Backtest Report</title>"
      << "<style>"
      << "body{font-family:-apple-system,BlinkMacSystemFont,sans-serif;max-width:1020px;margin:32px auto;padding:0 20px;color:#111;background:#fafafa}"
      << "h1{font-size:22px;margin:0 0 6px}h2{font-size:15px;margin:26px 0 10px;text-transform:uppercase;letter-spacing:.05em;color:#444}"
      << ".sub{color:#666;font-size:13px;margin-bottom:18px}"
      << ".hero{background:#111;color:#fff;padding:22px 24px;border-radius:10px;display:flex;justify-content:space-between;align-items:center;flex-wrap:wrap;gap:16px}"
      << ".hero .big{font-size:34px;font-weight:700;font-family:ui-monospace,monospace}"
      << ".hero .pos{color:#7ef29d}.hero .neg{color:#ff8a80}"
      << ".grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(175px,1fr));gap:10px;margin-top:14px}"
      << ".card{background:#fff;border:1px solid #e5e5e5;border-radius:8px;padding:12px 14px}"
      << ".card .lbl{font-size:11px;color:#666;text-transform:uppercase;letter-spacing:.04em}"
      << ".card .val{font-size:18px;font-weight:600;margin-top:4px;font-family:ui-monospace,monospace}"
      << "table{width:100%;border-collapse:collapse;background:#fff;border:1px solid #e5e5e5;font-size:13px}"
      << "th,td{padding:8px 10px;border-bottom:1px solid #eee;text-align:right;font-family:ui-monospace,monospace}"
      << "th:first-child,td:first-child{text-align:left;font-family:inherit}"
      << "th{background:#f4f4f4;font-weight:600;font-size:11px;text-transform:uppercase;color:#444}"
      << ".warn{margin-top:20px;padding:12px 14px;background:#fff8e1;border:1px solid #ffe082;border-radius:6px;font-size:12px;color:#5d4037}"
      << ".muted{color:#777;font-size:12px}"
      << "</style></head><body>\n";

    h << "<h1>Quantariat Point-in-Time Backtest</h1>"
      << "<div class='sub'>" << htmlEscape(r.fromDate) << " &rarr; " << htmlEscape(r.toDate)
      << " &middot; " << m.tradingDays << " trading days &middot; " << r.tickerCount
      << " tickers &middot; fill=" << htmlEscape(r.fillModeStr)
      << " &middot; " << (r.wholeShares ? "whole shares" : "fractional")
      << " &middot; slippage=" << r.slippageBps << "/" << r.smallCapSlippageBps << " bps</div>\n";

    h << "<div class='hero'>"
      << "<div><div style='font-size:11px;opacity:.7;text-transform:uppercase'>Estimated Net Profit (CAD)</div>"
      << "<div class='big " << profitClass << "'>" << fmtSignedMoney(m.netProfitDollars)
      << "</div><div style='font-size:13px;opacity:.85'>"
      << fmtSignedPct(m.totalReturn) << " &middot; " << fmtSignedMoney(netUsd, "US$")
      << " eq.</div></div>"
      << "<div style='text-align:right;font-family:ui-monospace,monospace;font-size:13px'>"
      << "<div>Start: " << fmtMoney(m.startingEquity) << " &rarr; End: " << fmtMoney(m.endingEquity) << "</div>"
      << "<div>Est. / Month: " << fmtSignedMoney(m.avgMonthlyProfitDollars) << " CAD</div>"
      << "<div>Annualized: " << fmtSignedMoney(m.annualizedProfitDollars) << " CAD/yr</div>"
      << "<div>Fees/Slippage: -" << fmtMoney(m.totalSlippageFees) << " CAD</div>"
      << "</div></div>\n";

    h << "<div class='grid'>"
      << "<div class='card'><div class='lbl'>Sharpe / Sortino</div><div class='val'>"
      << std::fixed << std::setprecision(2) << m.sharpe << " / " << m.sortino << "</div></div>"
      << "<div class='card'><div class='lbl'>Max Drawdown</div><div class='val'>"
      << fmtPct(m.maxDrawdown) << "</div><div class='muted'>" << fmtMoney(m.maxDrawdownDollars)
      << " &middot; " << m.maxDrawdownDurationDays << "d</div></div>"
      << "<div class='card'><div class='lbl'>Win Rate / PF</div><div class='val'>"
      << fmtPct(m.winRate) << " / " << m.profitFactor << "</div><div class='muted'>"
      << m.tradeCount << " trades</div></div>"
      << "<div class='card'><div class='lbl'>vs " << htmlEscape(r.primary.spyBenchmark.name)
      << "</div><div class='val'>" << fmtSignedMoney(r.primary.spyBenchmark.excessProfitDollars)
      << "</div><div class='muted'>" << fmtSignedPct(r.primary.spyBenchmark.excessReturn) << "</div></div>"
      << "</div>\n";

    h << "<h2>Equity Curve (CAD)</h2>\n" << buildEquitySvg(r.primary.equityCurve) << "\n";

    if (!r.primary.capitalScenarios.empty()) {
        h << "<h2>What-If Profit by Starting Capital (CAD)</h2><table>"
          << "<tr><th>Starting Capital</th><th>Ending Equity</th><th>Net Profit</th>"
          << "<th>Est. / Month</th><th>Max Drawdown ($)</th></tr>\n";
        for (const auto& sc : r.primary.capitalScenarios) {
            h << "<tr><td>" << fmtMoney(sc.startingCash) << "</td><td>"
              << fmtMoney(sc.endingEquity) << "</td><td>" << fmtSignedMoney(sc.netProfitDollars)
              << "</td><td>" << fmtSignedMoney(sc.monthlyProfitDollars) << "</td><td>"
              << fmtMoney(sc.maxDrawdownDollars) << "</td></tr>\n";
        }
        h << "</table>\n";
    }

    if (r.hasAbV2) {
        h << "<h2>A/B Comparison: v2_range_reversion.R</h2><table>"
          << "<tr><th>Configuration</th><th>Net Profit</th><th>Return</th><th>Sharpe</th><th>Max DD</th><th>Trades</th></tr>\n"
          << "<tr><td>" << htmlEscape(r.abBaseline.label) << "</td><td>" << fmtSignedMoney(r.abBaseline.netProfitDollars)
          << "</td><td>" << fmtSignedPct(r.abBaseline.totalReturn) << "</td><td>" << r.abBaseline.sharpe
          << "</td><td>" << fmtPct(r.abBaseline.maxDrawdown) << "</td><td>" << r.abBaseline.tradeCount << "</td></tr>\n"
          << "<tr><td>" << htmlEscape(r.abWithV2.label) << "</td><td>" << fmtSignedMoney(r.abWithV2.netProfitDollars)
          << "</td><td>" << fmtSignedPct(r.abWithV2.totalReturn) << "</td><td>" << r.abWithV2.sharpe
          << "</td><td>" << fmtPct(r.abWithV2.maxDrawdown) << "</td><td>" << r.abWithV2.tradeCount << "</td></tr>\n"
          << "</table>\n";
    }

    if (!r.perAlgoIc.empty()) {
        h << "<h2>Per-Algorithm Spearman Rank IC</h2><table>"
          << "<tr><th>Algorithm</th><th>Weight</th><th>1d IC</th><th>2d IC</th><th>3d IC</th><th>5d IC</th></tr>\n";
        for (const auto& a : r.perAlgoIc) {
            h << "<tr><td>" << htmlEscape(a.algoId) << (a.enabled ? "" : " <span class='muted'>(off)</span>")
              << "</td><td>" << std::setprecision(2) << a.weight << "</td>";
            for (const auto& hs : a.horizons) {
                h << "<td>" << std::showpos << std::setprecision(3) << hs.meanRankIc << std::noshowpos << "</td>";
            }
            h << "</tr>\n";
        }
        h << "</table>\n";
    }

    if (!r.ablation.empty()) {
        h << "<h2>Leave-One-Out Ablation</h2><table>"
          << "<tr><th>Dropped Algo</th><th>Net Profit</th><th>&Delta; Profit</th><th>Sharpe</th><th>&Delta; Sharpe</th><th>Max DD</th></tr>\n";
        for (const auto& a : r.ablation) {
            h << "<tr><td>" << htmlEscape(a.droppedAlgo) << "</td><td>" << fmtSignedMoney(a.netProfitDollars)
              << "</td><td>" << fmtSignedMoney(a.deltaProfitDollars) << "</td><td>"
              << std::setprecision(2) << a.sharpe << "</td><td>" << std::showpos << a.deltaSharpe
              << std::noshowpos << "</td><td>" << fmtPct(a.maxDrawdown) << "</td></tr>\n";
        }
        h << "</table>\n";
    }

    h << "<div class='warn'>" << htmlEscape(r.survivorshipBiasWarning) << "</div>\n"
      << "</body></html>\n";
    return h.str();
}

void BacktestReportWriter::writeFile(const std::string& path, const std::string& content) {
    std::filesystem::path p(path);
    if (p.has_parent_path()) {
        std::error_code ec;
        std::filesystem::create_directories(p.parent_path(), ec);
    }
    std::ofstream out(path, std::ios::trunc);
    if (!out.is_open()) {
        throw std::runtime_error("Failed to write report file: " + path);
    }
    out << content;
}

}  // namespace quantariat