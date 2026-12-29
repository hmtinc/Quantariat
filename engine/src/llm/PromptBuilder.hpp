#pragma once

#include "core/Types.hpp"
#include "data/MarketData.hpp"
#include "data/OptionsSource.hpp"
#include "storage/Repositories.hpp"

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace quantariat {

struct NewsPromptLimits {
    bool includeGeneralMacro = true;
    int maxHeadlinesPerTicker = 5;
    int maxMarketHeadlines = 5;
    int newsCharBudget = 6000;
};

class PromptBuilder {
public:
    static std::string systemPrompt();
    static std::string criticSystemPrompt();

    static std::string buildShortlistPrompt(
        const std::vector<EvaluationRecord>& shortlist,
        const std::map<std::string, std::vector<Headline>>& newsByTicker,
        const LedgerState& ledger,
        const std::vector<PositionRecord>& openPositions,
        int64_t nowUnix = 0,
        const std::map<std::string, std::string>* exchangeByTicker = nullptr,
        const NewsPromptLimits& newsLimits = NewsPromptLimits{},
        const std::map<std::string, OptionsSnapshot>* optionsByTicker = nullptr,
        const std::map<std::string, std::vector<AlgoScoreSummary>>* algoScoresByTicker = nullptr);
};

}  // namespace quantariat
