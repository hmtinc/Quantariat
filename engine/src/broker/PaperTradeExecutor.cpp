#include "broker/PaperTradeExecutor.hpp"

#include "core/MarketHours.hpp"

#include <algorithm>
#include <iomanip>
#include <map>
#include <set>
#include <sstream>

namespace quantariat {
namespace {

std::string lookupExchange(const std::string& ticker,
                           const std::map<std::string, std::string>* exchangeByTicker) {
    if (exchangeByTicker) {
        auto it = exchangeByTicker->find(ticker);
        if (it != exchangeByTicker->end()) return it->second;
    }
    return "";
}

std::string marketSuffix(const MarketStatus& ms) {
    if (ms.session == MarketSession::Extended23x5) {
        return " [" + ms.exchange + " extended 23/5]";
    }
    if (!ms.isOpen) {
        return " [warning: " + ms.exchange + " CLOSED]";
    }
    return "";
}

}  // namespace

ExecutionSummary PaperTradeExecutor::execute(
    const std::vector<OrderProposal>& proposals,
    const std::vector<EvaluationRecord>& shortlist,
    LedgerRepo& ledgerRepo,
    PaperBroker& broker,
    const RiskGuardrails& guardrails,
    int64_t nowUnix,
    bool blockClosedMarket,
    const std::map<std::string, std::string>* exchangeByTicker) {
    ExecutionSummary summary;
    auto state = ledgerRepo.getState();
    if (state.activeMode != "paper") {
        summary.lines.push_back("SKIP: auto-execution is only enabled in paper mode (active=" +
                                state.activeMode + ")");
        return summary;
    }

    // 1. Auto-exit any open positions past max_hold_hours.
    auto openPositions = ledgerRepo.listOpenPositions();
    auto exits = guardrails.planMaxHoldExits(openPositions, nowUnix);
    for (const auto& ex : exits) {
        auto ms = MarketHours::status(ex.ticker, lookupExchange(ex.ticker, exchangeByTicker), nowUnix);
        if (blockClosedMarket && !ms.isOpen) {
            ++summary.skipped;
            summary.lines.push_back("SKIP SELL (max_hold) " + ex.ticker + ": " +
                                    ms.exchange + " " + ms.detail);
            continue;
        }
        try {
            auto fill = broker.sell(ex.ticker, ex.qty);
            ++summary.sells;
            std::ostringstream oss;
            oss << std::fixed << std::setprecision(2)
                << "SELL (max_hold) " << fill.ticker << " qty=" << std::setprecision(3) << fill.qty
                << " @" << std::setprecision(2) << fill.price << " fee=$" << fill.fee
                << marketSuffix(ms);
            summary.lines.push_back(oss.str());
        } catch (const std::exception& err) {
            ++summary.skipped;
            summary.lines.push_back("SKIP SELL " + ex.ticker + ": " + err.what());
        }
    }

    // Refresh state/positions after any exits.
    openPositions = ledgerRepo.listOpenPositions();
    state = ledgerRepo.getState();
    std::set<std::string> heldTickers;
    std::map<std::string, double> heldQty;
    std::map<std::string, PositionRecord> heldPos;
    for (const auto& p : openPositions) {
        heldTickers.insert(p.ticker);
        heldQty[p.ticker] = p.qty;
        heldPos[p.ticker] = p;
    }

    std::map<std::string, double> gkyzByTicker;
    for (const auto& e : shortlist) {
        gkyzByTicker[e.ticker] = e.gkyzVol;
    }

    int buysLast24h = ledgerRepo.countBuysSince(nowUnix - 86400LL);
    const auto& gCfg = guardrails.config();

    // 2. Execute approved LLM Gate proposals.
    for (const auto& prop : proposals) {
        if (prop.side == "sell") {
            if (!heldTickers.count(prop.ticker)) {
                ++summary.skipped;
                summary.lines.push_back("SKIP SELL " + prop.ticker + ": no open position");
                continue;
            }
            if (!guardrails.meetsMinHold(heldPos[prop.ticker], nowUnix)) {
                const double heldHrs = std::max(0.0, static_cast<double>(nowUnix - heldPos[prop.ticker].openedAt) / 3600.0);
                ++summary.skipped;
                std::ostringstream oss;
                oss << std::fixed << std::setprecision(1)
                    << "SKIP SELL " << prop.ticker << ": min_hold period not met ("
                    << heldHrs << "h elapsed)";
                summary.lines.push_back(oss.str());
                continue;
            }
            auto ms = MarketHours::status(prop.ticker, lookupExchange(prop.ticker, exchangeByTicker), nowUnix);
            if (blockClosedMarket && !ms.isOpen) {
                ++summary.skipped;
                summary.lines.push_back("SKIP SELL " + prop.ticker + ": " +
                                        ms.exchange + " " + ms.detail);
                continue;
            }
            try {
                auto fill = broker.sell(prop.ticker, heldQty[prop.ticker]);
                ++summary.sells;
                heldTickers.erase(prop.ticker);
                state = ledgerRepo.getState();
                std::ostringstream oss;
                oss << std::fixed << std::setprecision(2)
                    << "SELL (llm) " << fill.ticker << " qty=" << std::setprecision(3) << fill.qty
                    << " @" << std::setprecision(2) << fill.price << " fee=$" << fill.fee
                    << marketSuffix(ms);
                summary.lines.push_back(oss.str());
            } catch (const std::exception& err) {
                ++summary.skipped;
                summary.lines.push_back("SKIP SELL " + prop.ticker + ": " + err.what());
            }
            continue;
        }

        if (prop.side != "buy") continue;
        if (heldTickers.count(prop.ticker)) {
            ++summary.skipped;
            summary.lines.push_back("SKIP BUY " + prop.ticker + ": position already open");
            continue;
        }
        if (gCfg.maxOpenPositions > 0 && static_cast<int>(heldTickers.size()) >= gCfg.maxOpenPositions) {
            ++summary.skipped;
            summary.lines.push_back("SKIP BUY " + prop.ticker + ": max_open_positions (" +
                                    std::to_string(gCfg.maxOpenPositions) + ") reached");
            continue;
        }
        if (gCfg.maxNewBuysPerDay > 0 && buysLast24h >= gCfg.maxNewBuysPerDay) {
            ++summary.skipped;
            summary.lines.push_back("SKIP BUY " + prop.ticker + ": max_new_buys_per_day (" +
                                    std::to_string(gCfg.maxNewBuysPerDay) + ") reached");
            continue;
        }

        double gkyzVol = gkyzByTicker.count(prop.ticker) ? gkyzByTicker[prop.ticker] : 0.0;
        if (gCfg.minGkyzVol > 0.0 && gkyzVol > 0.0 && gkyzVol < gCfg.minGkyzVol) {
            ++summary.skipped;
            std::ostringstream oss;
            oss << std::fixed << std::setprecision(2)
                << "SKIP BUY " << prop.ticker << ": gkyz_vol (" << (gkyzVol * 100.0)
                << "%) below min_gkyz_vol (" << (gCfg.minGkyzVol * 100.0) << "%)";
            summary.lines.push_back(oss.str());
            continue;
        }

        auto ms = MarketHours::status(prop.ticker, lookupExchange(prop.ticker, exchangeByTicker), nowUnix);
        if (blockClosedMarket && !ms.isOpen) {
            ++summary.skipped;
            summary.lines.push_back("SKIP BUY " + prop.ticker + ": " +
                                    ms.exchange + " " + ms.detail);
            continue;
        }

        double dollars = guardrails.computePositionSize(state.cashAvailable, state.equityTotal, gkyzVol);
        if (prop.targetDollars > 0.0 && dollars > prop.targetDollars) {
            dollars = prop.targetDollars;
        }
        if (dollars <= 0.0) {
            ++summary.skipped;
            summary.lines.push_back("SKIP BUY " + prop.ticker + ": insufficient cash or below min order size");
            continue;
        }

        try {
            auto fill = broker.buy(prop.ticker, dollars);
            ++summary.buys;
            ++buysLast24h;
            heldTickers.insert(prop.ticker);
            state = ledgerRepo.getState();
            std::ostringstream oss;
            oss << std::fixed << std::setprecision(2)
                << "BUY (llm) " << fill.ticker << " $" << dollars
                << " qty=" << std::setprecision(3) << fill.qty
                << " @" << std::setprecision(2) << fill.price << " fee=$" << fill.fee
                << marketSuffix(ms);
            summary.lines.push_back(oss.str());
        } catch (const std::exception& err) {
            ++summary.skipped;
            summary.lines.push_back("SKIP BUY " + prop.ticker + ": " + err.what());
        }
    }

    return summary;
}

}  // namespace quantariat
