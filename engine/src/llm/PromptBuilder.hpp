#pragma once

#include "core/Types.hpp"
#include "data/MarketData.hpp"
#include "storage/Repositories.hpp"

#include <map>
#include <string>
#include <vector>

namespace quantariat {

class PromptBuilder {
public:
    static std::string systemPrompt();
    static std::string criticSystemPrompt();

    static std::string buildShortlistPrompt(
        const std::vector<EvaluationRecord>& shortlist,
        const std::map<std::string, std::vector<Headline>>& newsByTicker,
        const LedgerState& ledger,
        const std::vector<PositionRecord>& openPositions);
};

}  // namespace quantariat
