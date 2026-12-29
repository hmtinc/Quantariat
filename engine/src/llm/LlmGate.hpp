#pragma once

#include "core/Types.hpp"
#include "llm/CliLlmClient.hpp"
#include "llm/PromptBuilder.hpp"
#include "storage/Repositories.hpp"

#include <map>
#include <memory>
#include <string>
#include <vector>

namespace quantariat {

struct LlmDecision {
    std::string ticker;
    std::string decision;  // "approve" | "veto"
    std::string side;      // "buy" | "sell" | "hold"
    double targetDollars = 0.0;
    std::string reason;
};

struct LlmGateResult {
    std::vector<OrderProposal> proposals;
    std::vector<LlmResponse> rawResponses;
    int64_t auditRunId = 0;
};

class LlmGate {
public:
    LlmGate(std::string mode,
            std::vector<std::shared_ptr<ILlmClient>> clients,
            LlmAuditRepo* auditRepo = nullptr);

    LlmGateResult evaluateShortlist(
        const std::vector<EvaluationRecord>& shortlist,
        const std::map<std::string, std::vector<Headline>>& newsByTicker,
        const LedgerState& ledger,
        const std::vector<PositionRecord>& openPositions,
        int64_t nowUnix = 0,
        const std::map<std::string, std::string>* exchangeByTicker = nullptr,
        const NewsPromptLimits& newsLimits = NewsPromptLimits{},
        const std::map<std::string, OptionsSnapshot>* optionsByTicker = nullptr,
        const std::map<std::string, std::vector<AlgoScoreSummary>>* algoScoresByTicker = nullptr);

    static std::string extractJsonPayload(const std::string& rawText);
    static std::vector<LlmDecision> parseDecisions(const std::string& rawText);

private:
    std::string mode_;  // "single" | "consensus" | "critic"
    std::vector<std::shared_ptr<ILlmClient>> clients_;
    LlmAuditRepo* auditRepo_;
};

}  // namespace quantariat
