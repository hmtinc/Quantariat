#pragma once

#include "backtest/BacktestTypes.hpp"

#include <string>

namespace quantariat {

class BacktestReportWriter {
public:
    static std::string formatCliSummary(const BacktestReport& report);
    static std::string toJson(const BacktestReport& report);
    static std::string toHtml(const BacktestReport& report);
    static void writeFile(const std::string& path, const std::string& content);
};

}  // namespace quantariat