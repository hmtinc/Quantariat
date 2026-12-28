#pragma once

#include "core/Types.hpp"

#include <cstdint>
#include <string>

namespace quantariat {

struct Quote {
    std::string ticker;
    double price = 0.0;
    double bid = 0.0;
    double ask = 0.0;
    int64_t timestamp = 0;
};

// Intentionally minimal broker surface: quote, buy, sell ONLY.
class IBroker {
public:
    virtual ~IBroker() = default;
    virtual Quote quote(const std::string& ticker) = 0;
    virtual FillRecord buy(const std::string& ticker, double dollars) = 0;
    virtual FillRecord sell(const std::string& ticker, double qty) = 0;
};

}  // namespace quantariat
