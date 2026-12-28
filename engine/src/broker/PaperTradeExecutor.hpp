#pragma once

#include "broker/PaperBroker.hpp"
#include "core/Types.hpp"
#include "signal/RiskGuardrails.hpp"
#include "storage/Repositories.hpp"

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace quantariat {

struct ExecutionSummary {
    int buys = 0;
    int sells = 0;
    int skipped = 0;
    std::vector<std::string> lines;
};

// Executes max-hold exits and approved LlmGate proposals through PaperBroker
// under strict RiskGuardrails (only called when active_mode == "paper").
class PaperTradeExecutor {
public:
    static ExecutionSummary execute(
        const std::vector<OrderProposal>& proposals,
        const std::vector<EvaluationRecord>& shortlist,
        LedgerRepo& ledgerRepo,
        PaperBroker& broker,
        const RiskGuardrails& guardrails,
        int64_t nowUnix,
        bool blockClosedMarket = false,
        const std::map<std::string, std::string>* exchangeByTicker = nullptr);
};

}  // namespace quantariat
