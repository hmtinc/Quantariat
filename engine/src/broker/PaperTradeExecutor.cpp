#include "broker/PaperTradeExecutor.hpp"

#include <algorithm>
#include <iomanip>
#include <map>
#include <set>
#include <sstream>

namespace quantariat {

ExecutionSummary PaperTradeExecutor::execute(
    const std::vector<OrderProposal>& proposals,
    const std::vector<EvaluationRecord>& shortlist,
    LedgerRepo& ledgerRepo,
    PaperBroker& broker,
    const RiskGuardrails& guardrails,
    int64_t nowUnix) {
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
        try {
            auto fill = broker.sell(ex.ticker, ex.qty);
            ++summary.sells;
            std::ostringstream oss;
            oss << std::fixed << std::setprecision(2)
                << "SELL (max_hold) " << fill.ticker << " qty=" << std::setprecision(3) << fill.qty
                << " @" << std::setprecision(2) << fill.price << " fee=$" << fill.fee;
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
    for (const auto& p : openPositions) {
        heldTickers.insert(p.ticker);
        heldQty[p.ticker] = p.qty;
    }

    std::map<std::string, double> gkyzByTicker;
    for (const auto& e : shortlist) {
        gkyzByTicker[e.ticker] = e.gkyzVol;
    }

    // 2. Execute approved LLM Gate proposals.
    for (const auto& prop : proposals) {
        if (prop.side == "sell") {
            if (!heldTickers.count(prop.ticker)) {
                ++summary.skipped;
                summary.lines.push_back("SKIP SELL " + prop.ticker + ": no open position");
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
                    << " @" << std::setprecision(2) << fill.price << " fee=$" << fill.fee;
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

        double gkyzVol = gkyzByTicker.count(prop.ticker) ? gkyzByTicker[prop.ticker] : 0.0;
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
            heldTickers.insert(prop.ticker);
            state = ledgerRepo.getState();
            std::ostringstream oss;
            oss << std::fixed << std::setprecision(2)
                << "BUY (llm) " << fill.ticker << " $" << dollars
                << " qty=" << std::setprecision(3) << fill.qty
                << " @" << std::setprecision(2) << fill.price << " fee=$" << fill.fee;
            summary.lines.push_back(oss.str());
        } catch (const std::exception& err) {
            ++summary.skipped;
            summary.lines.push_back("SKIP BUY " + prop.ticker + ": " + err.what());
        }
    }

    return summary;
}

}  // namespace quantariat
