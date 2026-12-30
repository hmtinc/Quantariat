#include "backtest/BacktestMetrics.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <map>
#include <numeric>
#include <stdexcept>

namespace quantariat {
namespace {

std::vector<double> averageRanks(const std::vector<double>& v) {
    const size_t n = v.size();
    std::vector<size_t> order(n);
    std::iota(order.begin(), order.end(), 0);
    std::sort(order.begin(), order.end(), [&](size_t a, size_t b) { return v[a] < v[b]; });

    std::vector<double> ranks(n, 0.0);
    size_t i = 0;
    while (i < n) {
        size_t j = i;
        while (j + 1 < n && v[order[j + 1]] == v[order[i]]) {
            ++j;
        }
        double avgRank = 0.5 * static_cast<double>(i + j) + 1.0;
        for (size_t k = i; k <= j; ++k) {
            ranks[order[k]] = avgRank;
        }
        i = j + 1;
    }
    return ranks;
}

double computeMean(const std::vector<double>& v) {
    if (v.empty()) return 0.0;
    double sum = 0.0;
    for (double x : v) sum += x;
    return sum / static_cast<double>(v.size());
}

double computeStd(const std::vector<double>& v, double mean) {
    if (v.size() < 2) return 0.0;
    double acc = 0.0;
    for (double x : v) {
        double d = x - mean;
        acc += d * d;
    }
    return std::sqrt(acc / static_cast<double>(v.size() - 1));
}

}  // namespace

std::string BacktestMetrics::formatDateUtc(int64_t unixSec) {
    std::time_t tt = static_cast<std::time_t>(unixSec);
    std::tm utc{};
    gmtime_r(&tt, &utc);
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02d",
                  utc.tm_year + 1900, utc.tm_mon + 1, utc.tm_mday);
    return std::string(buf);
}

int64_t BacktestMetrics::parseDateUtc(const std::string& yyyyMmDd) {
    if (yyyyMmDd.size() < 10) {
        throw std::runtime_error("Invalid date format (expected YYYY-MM-DD): " + yyyyMmDd);
    }
    int y = std::stoi(yyyyMmDd.substr(0, 4));
    int m = std::stoi(yyyyMmDd.substr(5, 2));
    int d = std::stoi(yyyyMmDd.substr(8, 2));
    std::tm utc{};
    utc.tm_year = y - 1900;
    utc.tm_mon = m - 1;
    utc.tm_mday = d;
    utc.tm_hour = 0;
    utc.tm_min = 0;
    utc.tm_sec = 0;
    utc.tm_isdst = 0;
    return static_cast<int64_t>(timegm(&utc));
}

PortfolioMetrics BacktestMetrics::computePortfolioMetrics(
    const std::vector<EquityPoint>& curve,
    const std::vector<ClosedTrade>& trades,
    double startingCash,
    double totalNotionalTraded,
    double endingFxUsdCad) {
    PortfolioMetrics m;
    m.startingEquity = startingCash;
    m.endingEquity = curve.empty() ? startingCash : curve.back().equity;
    m.tradingDays = static_cast<int>(curve.size());
    m.endingFxUsdCad = endingFxUsdCad > 0.0 ? endingFxUsdCad : 1.38;

    if (startingCash > 0.0) {
        m.totalReturn = (m.endingEquity - startingCash) / startingCash;
    }

    double years = std::max(1.0 / 252.0, static_cast<double>(m.tradingDays) / 252.0);
    if (startingCash > 0.0 && m.endingEquity > 0.0 && m.tradingDays >= 2) {
        m.cagr = std::pow(m.endingEquity / startingCash, 1.0 / years) - 1.0;
    }

    m.netProfitDollars = m.endingEquity - startingCash;
    m.avgWeeklyProfitDollars = (m.tradingDays > 0) ? (m.netProfitDollars / (m.tradingDays / 5.0)) : 0.0;
    m.avgMonthlyProfitDollars = (m.tradingDays > 0) ? (m.netProfitDollars / (m.tradingDays / 21.0)) : 0.0;
    m.annualizedProfitDollars = (m.tradingDays > 0) ? (m.netProfitDollars * (252.0 / m.tradingDays)) : 0.0;

    // Daily returns, Sharpe, Sortino, drawdown duration, best/worst day dollars.
    std::vector<double> dailyRets;
    dailyRets.reserve(curve.size());
    double peak = startingCash;
    int curDdDays = 0;
    int maxDdDays = 0;
    double bestDay = 0.0;
    double worstDay = 0.0;
    bool firstDayDiff = true;

    for (size_t i = 0; i < curve.size(); ++i) {
        double eq = curve[i].equity;
        if (eq > peak) {
            peak = eq;
            curDdDays = 0;
        } else {
            ++curDdDays;
            if (curDdDays > maxDdDays) maxDdDays = curDdDays;
        }
        double ddDollar = peak - eq;
        if (ddDollar > m.maxDrawdownDollars) m.maxDrawdownDollars = ddDollar;
        double ddPct = (peak > 0.0) ? (ddDollar / peak) : 0.0;
        if (ddPct > m.maxDrawdown) m.maxDrawdown = ddPct;

        if (i > 0 && curve[i - 1].equity > 0.0) {
            double diffDollar = eq - curve[i - 1].equity;
            if (firstDayDiff) {
                bestDay = diffDollar;
                worstDay = diffDollar;
                firstDayDiff = false;
            } else {
                bestDay = std::max(bestDay, diffDollar);
                worstDay = std::min(worstDay, diffDollar);
            }
            dailyRets.push_back((eq - curve[i - 1].equity) / curve[i - 1].equity);
        }
    }
    m.maxDrawdownDurationDays = maxDdDays;
    m.bestDayProfitDollars = bestDay;
    m.worstDayProfitDollars = worstDay;

    if (dailyRets.size() >= 2) {
        double meanRet = computeMean(dailyRets);
        double stdRet = computeStd(dailyRets, meanRet);
        if (stdRet > 1e-12) {
            m.sharpe = (meanRet / stdRet) * std::sqrt(252.0);
        }
        double negSq = 0.0;
        int negCount = 0;
        for (double r : dailyRets) {
            if (r < 0.0) {
                negSq += r * r;
                ++negCount;
            }
        }
        if (negCount > 0) {
            double downDev = std::sqrt(negSq / static_cast<double>(dailyRets.size()));
            if (downDev > 1e-12) {
                m.sortino = (meanRet / downDev) * std::sqrt(252.0);
            }
        }
    }

    if (m.maxDrawdown > 1e-12) {
        m.calmar = m.cagr / m.maxDrawdown;
    }

    // Trade-level stats & dollar profit breakdown.
    m.tradeCount = static_cast<int>(trades.size());
    double sumWins = 0.0;
    double sumLosses = 0.0;
    double sumHold = 0.0;
    double sumTradeNet = 0.0;

    for (size_t i = 0; i < trades.size(); ++i) {
        const auto& tr = trades[i];
        m.grossProfitDollars += tr.grossPnlCad;
        m.totalSlippageFees += tr.feesCad;
        sumTradeNet += tr.netPnlCad;
        sumHold += tr.holdDays;

        if (i == 0) {
            m.bestTradeProfitDollars = tr.netPnlCad;
            m.worstTradeProfitDollars = tr.netPnlCad;
        } else {
            m.bestTradeProfitDollars = std::max(m.bestTradeProfitDollars, tr.netPnlCad);
            m.worstTradeProfitDollars = std::min(m.worstTradeProfitDollars, tr.netPnlCad);
        }

        if (tr.netPnlCad > 0.0) {
            ++m.winningTrades;
            sumWins += tr.netPnlCad;
        } else {
            ++m.losingTrades;
            sumLosses += std::abs(tr.netPnlCad);
        }
    }

    if (m.tradeCount > 0) {
        m.winRate = static_cast<double>(m.winningTrades) / static_cast<double>(m.tradeCount);
        m.avgHoldDays = sumHold / static_cast<double>(m.tradeCount);
        m.avgTradeProfitDollars = sumTradeNet / static_cast<double>(m.tradeCount);
    }
    if (m.winningTrades > 0) {
        m.avgWinDollars = sumWins / static_cast<double>(m.winningTrades);
    }
    if (m.losingTrades > 0) {
        m.avgLossDollars = -sumLosses / static_cast<double>(m.losingTrades);
    }
    if (sumLosses > 1e-12) {
        m.profitFactor = sumWins / sumLosses;
    } else if (sumWins > 0.0) {
        m.profitFactor = 999.0;
    }

    double avgEquity = 0.0;
    if (!curve.empty()) {
        for (const auto& pt : curve) avgEquity += pt.equity;
        avgEquity /= static_cast<double>(curve.size());
    } else {
        avgEquity = startingCash;
    }
    if (avgEquity > 1e-9) {
        m.turnover = totalNotionalTraded / avgEquity;
    }

    return m;
}

BenchmarkMetrics BacktestMetrics::computeBenchmarkMetrics(
    const std::string& name,
    const std::vector<EquityPoint>& curve,
    bool isSpy,
    double startingCash,
    const PortfolioMetrics& strategyMetrics) {
    BenchmarkMetrics bm;
    bm.name = name;
    bm.startingEquity = startingCash;
    if (curve.empty()) {
        bm.endingEquity = startingCash;
        return bm;
    }

    auto val = [&](const EquityPoint& pt) { return isSpy ? pt.benchmarkEquity : pt.equalWeightEquity; };
    bm.endingEquity = val(curve.back());
    if (bm.endingEquity <= 0.0) {
        bm.endingEquity = startingCash;
        return bm;
    }

    bm.netProfitDollars = bm.endingEquity - startingCash;
    bm.totalReturn = (startingCash > 0.0) ? (bm.netProfitDollars / startingCash) : 0.0;
    double years = std::max(1.0 / 252.0, static_cast<double>(curve.size()) / 252.0);
    if (startingCash > 0.0 && curve.size() >= 2) {
        bm.cagr = std::pow(bm.endingEquity / startingCash, 1.0 / years) - 1.0;
    }

    double peak = startingCash;
    std::vector<double> rets;
    for (size_t i = 0; i < curve.size(); ++i) {
        double eq = val(curve[i]);
        if (eq > peak) peak = eq;
        if (peak > 0.0) bm.maxDrawdown = std::max(bm.maxDrawdown, (peak - eq) / peak);
        if (i > 0) {
            double prev = val(curve[i - 1]);
            if (prev > 0.0) rets.push_back((eq - prev) / prev);
        }
    }
    if (rets.size() >= 2) {
        double meanR = computeMean(rets);
        double stdR = computeStd(rets, meanR);
        if (stdR > 1e-12) bm.sharpe = (meanR / stdR) * std::sqrt(252.0);
    }

    bm.excessProfitDollars = strategyMetrics.netProfitDollars - bm.netProfitDollars;
    bm.excessReturn = strategyMetrics.totalReturn - bm.totalReturn;
    return bm;
}

std::vector<CapitalScenario> BacktestMetrics::buildCapitalScenarios(
    const PortfolioMetrics& metrics,
    const std::vector<double>& capitals) {
    std::vector<CapitalScenario> out;
    out.reserve(capitals.size());
    for (double cap : capitals) {
        CapitalScenario sc;
        sc.startingCash = cap;
        sc.netProfitDollars = cap * metrics.totalReturn;
        sc.endingEquity = cap + sc.netProfitDollars;
        sc.monthlyProfitDollars = (metrics.tradingDays > 0)
                                      ? sc.netProfitDollars / (metrics.tradingDays / 21.0)
                                      : 0.0;
        sc.maxDrawdownDollars = cap * metrics.maxDrawdown;
        out.push_back(sc);
    }
    return out;
}

double BacktestMetrics::spearmanCorrelation(const std::vector<double>& x,
                                            const std::vector<double>& y) {
    if (x.size() != y.size() || x.size() < 3) return 0.0;
    auto rx = averageRanks(x);
    auto ry = averageRanks(y);
    double mx = computeMean(rx);
    double my = computeMean(ry);
    double num = 0.0, dx2 = 0.0, dy2 = 0.0;
    for (size_t i = 0; i < rx.size(); ++i) {
        double dx = rx[i] - mx;
        double dy = ry[i] - my;
        num += dx * dy;
        dx2 += dx * dx;
        dy2 += dy * dy;
    }
    double denom = std::sqrt(dx2 * dy2);
    if (denom <= 1e-12) return 0.0;
    return num / denom;
}

std::vector<AlgoIcMetrics> BacktestMetrics::computePerAlgoIc(
    const BacktestBarMap& data,
    const SignalTensor& tensor,
    const std::vector<int>& horizons,
    double longThreshold) {
    std::vector<AlgoIcMetrics> out;
    for (const auto& algo : tensor.algos) {
        AlgoIcMetrics metrics;
        metrics.algoId = algo.id;
        metrics.name = algo.name;
        metrics.weight = algo.weight;
        metrics.enabled = algo.enabled;

        for (int h : horizons) {
            std::vector<double> dailyIcs;
            std::vector<double> dailyLongRets;
            int hits = 0;
            int totalLongs = 0;

            for (const auto& [d, tickerMap] : tensor.byDateTicker) {
                std::vector<double> scores;
                std::vector<double> fwdRets;

                for (const auto& [tk, resVec] : tickerMap) {
                    const auto* found = static_cast<const AlgoResult*>(nullptr);
                    for (const auto& r : resVec) {
                        if (r.algoId == algo.id) {
                            found = &r;
                            break;
                        }
                    }
                    if (!found) continue;

                    auto bit = data.barsByTicker.find(tk);
                    auto iit = data.indexByTickerDate.find(tk);
                    if (bit == data.barsByTicker.end() || iit == data.indexByTickerDate.end()) continue;
                    auto dit = iit->second.find(d);
                    if (dit == iit->second.end()) continue;
                    size_t idx = dit->second;
                    if (idx + static_cast<size_t>(h) >= bit->second.size()) continue;
                    double c0 = bit->second[idx].c;
                    double ch = bit->second[idx + static_cast<size_t>(h)].c;
                    if (c0 <= 0.0) continue;
                    double ret = (ch - c0) / c0;

                    scores.push_back(found->score);
                    fwdRets.push_back(ret);

                    if (found->score >= longThreshold) {
                        dailyLongRets.push_back(ret);
                        ++totalLongs;
                        if (ret > 0.0) ++hits;
                    }
                }

                if (scores.size() >= 5) {
                    dailyIcs.push_back(spearmanCorrelation(scores, fwdRets));
                }
            }

            HorizonIcStats hs;
            hs.horizonDays = h;
            hs.sampleDays = static_cast<int>(dailyIcs.size());
            if (!dailyIcs.empty()) {
                hs.meanRankIc = computeMean(dailyIcs);
                hs.stdRankIc = computeStd(dailyIcs, hs.meanRankIc);
                if (hs.stdRankIc > 1e-12) {
                    hs.ir = hs.meanRankIc / hs.stdRankIc;
                    hs.tStat = hs.meanRankIc / (hs.stdRankIc / std::sqrt(static_cast<double>(dailyIcs.size())));
                }
            }
            if (totalLongs > 0) {
                hs.hitRate = static_cast<double>(hits) / static_cast<double>(totalLongs);
                hs.meanLongReturn = computeMean(dailyLongRets);
            }
            metrics.horizons.push_back(hs);
        }

        out.push_back(std::move(metrics));
    }
    return out;
}

}  // namespace quantariat