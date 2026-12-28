#include "broker/PaperBroker.hpp"

#include "core/Clock.hpp"

#include <algorithm>
#include <stdexcept>

namespace quantariat {

PaperBroker::PaperBroker(LedgerRepo& ledgerRepo,
                         double slippageBps,
                         QuoteFn quoteProvider)
    : ledgerRepo_(ledgerRepo),
      slippageBps_(std::max(0.0, slippageBps)),
      quoteProvider_(std::move(quoteProvider)) {}

Quote PaperBroker::quote(const std::string& ticker) {
    if (quoteProvider_) {
        return quoteProvider_(ticker);
    }
    throw std::runtime_error("PaperBroker has no quote provider configured for " + ticker);
}

FillRecord PaperBroker::buy(const std::string& ticker, double dollars) {
    if (dollars <= 0.0) {
        throw std::runtime_error("Buy amount must be positive");
    }
    Quote q = quote(ticker);
    if (q.price <= 0.0) {
        throw std::runtime_error("Invalid quote price for " + ticker);
    }

    auto state = ledgerRepo_.getState();
    const double slipFrac = slippageBps_ / 10000.0;
    const double fillPrice = q.price * (1.0 + slipFrac);
    const double qty = dollars / fillPrice;
    const double fee = dollars * slipFrac;
    const double totalCost = qty * fillPrice;

    if (totalCost > state.cashAvailable + 1e-6) {
        throw std::runtime_error("Insufficient cash for paper buy of " + ticker);
    }

    const int64_t now = q.timestamp > 0 ? q.timestamp : nowUnixSeconds();
    FillRecord fill;
    fill.t = now;
    fill.ticker = ticker;
    fill.side = "buy";
    fill.broker = "paper";
    fill.qty = qty;
    fill.price = fillPrice;
    fill.fee = fee;
    fill.isPaper = true;

    PositionRecord pos;
    pos.ticker = ticker;
    pos.broker = "paper";
    pos.qty = qty;
    pos.avgEntry = fillPrice;
    pos.openedAt = now;
    pos.stopPrice = fillPrice * 0.95;
    pos.targetPrice = fillPrice * 1.07;
    pos.status = "open";

    int64_t posId = ledgerRepo_.openPosition(pos);
    ledgerRepo_.insertTrade(fill, posId, "paper_buy");

    state.cashAvailable = std::max(0.0, state.cashAvailable - totalCost);
    ledgerRepo_.updateState(state);

    return fill;
}

FillRecord PaperBroker::sell(const std::string& ticker, double qty) {
    if (qty <= 0.0) {
        throw std::runtime_error("Sell qty must be positive");
    }
    auto positions = ledgerRepo_.listOpenPositions();
    auto it = std::find_if(positions.begin(), positions.end(),
                           [&](const PositionRecord& p) { return p.ticker == ticker; });
    if (it == positions.end()) {
        throw std::runtime_error("No open position for " + ticker);
    }

    const double sellQty = std::min(qty, it->qty);
    Quote q = quote(ticker);
    if (q.price <= 0.0) {
        throw std::runtime_error("Invalid quote price for " + ticker);
    }

    const double slipFrac = slippageBps_ / 10000.0;
    const double fillPrice = q.price * (1.0 - slipFrac);
    const double grossProceeds = sellQty * fillPrice;
    const double fee = grossProceeds * slipFrac;
    const int64_t now = q.timestamp > 0 ? q.timestamp : nowUnixSeconds();

    FillRecord fill;
    fill.t = now;
    fill.ticker = ticker;
    fill.side = "sell";
    fill.broker = "paper";
    fill.qty = sellQty;
    fill.price = fillPrice;
    fill.fee = fee;
    fill.isPaper = true;

    ledgerRepo_.insertTrade(fill, it->id, "paper_sell");
    if (sellQty >= it->qty - 1e-9) {
        ledgerRepo_.closePosition(it->id);
    } else {
        ledgerRepo_.updatePositionQtyAndEntry(it->id, it->qty - sellQty, it->avgEntry);
    }

    auto state = ledgerRepo_.getState();
    state.cashAvailable += grossProceeds;
    ledgerRepo_.updateState(state);

    return fill;
}

}  // namespace quantariat
