#pragma once

#include "broker/IBroker.hpp"
#include "storage/Repositories.hpp"

#include <functional>
#include <string>

namespace quantariat {

class PaperBroker : public IBroker {
public:
    using QuoteFn = std::function<Quote(const std::string&)>;

    PaperBroker(LedgerRepo& ledgerRepo,
                double slippageBps = 15.0,
                QuoteFn quoteProvider = nullptr);

    Quote quote(const std::string& ticker) override;
    FillRecord buy(const std::string& ticker, double dollars) override;
    FillRecord sell(const std::string& ticker, double qty) override;

private:
    LedgerRepo& ledgerRepo_;
    double slippageBps_;
    QuoteFn quoteProvider_;
};

}  // namespace quantariat
