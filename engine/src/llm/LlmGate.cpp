#include "llm/LlmGate.hpp"

#include "core/Clock.hpp"
#include "core/Json.hpp"
#include "llm/PromptBuilder.hpp"

#include <algorithm>
#include <set>

namespace quantariat {

LlmGate::LlmGate(std::string mode,
                 std::vector<std::shared_ptr<ILlmClient>> clients,
                 LlmAuditRepo* auditRepo)
    : mode_(mode.empty() ? "single" : std::move(mode)),
      clients_(std::move(clients)),
      auditRepo_(auditRepo) {}

std::string LlmGate::extractJsonPayload(const std::string& rawText) {
    // Strip <think>...</think> reasoning blocks emitted by local reasoning models (e.g. Qwen3 / DeepSeek-R1).
    std::string cleaned = rawText;
    while (true) {
        size_t tStart = cleaned.find("<think>");
        if (tStart == std::string::npos) break;
        size_t tEnd = cleaned.find("</think>", tStart + 7);
        if (tEnd == std::string::npos) {
            cleaned.erase(tStart);
            break;
        }
        cleaned.erase(tStart, (tEnd + 8) - tStart);
    }

    // Strip markdown ```json ... ``` fences if CLI/model wrapped the response.
    size_t fenceStart = cleaned.find("```");
    if (fenceStart != std::string::npos) {
        size_t nl = cleaned.find('\n', fenceStart);
        size_t fenceEnd = cleaned.find("```", nl == std::string::npos ? fenceStart + 3 : nl);
        if (nl != std::string::npos && fenceEnd != std::string::npos && fenceEnd > nl) {
            return cleaned.substr(nl + 1, fenceEnd - nl - 1);
        }
    }
    size_t arrStart = cleaned.find('[');
    size_t arrEnd = cleaned.rfind(']');
    if (arrStart != std::string::npos && arrEnd != std::string::npos && arrEnd > arrStart) {
        return cleaned.substr(arrStart, arrEnd - arrStart + 1);
    }
    return cleaned;
}

std::vector<LlmDecision> LlmGate::parseDecisions(const std::string& rawText) {
    std::vector<LlmDecision> out;
    std::string payload = extractJsonPayload(rawText);
    try {
        JsonValue root = JsonValue::parse(payload);
        if (!root.isArray()) return out;
        for (const auto& item : root.asArray()) {
            LlmDecision d;
            d.ticker = item.at("ticker").asString();
            if (d.ticker.empty()) continue;
            d.decision = item.at("decision").asString();
            d.side = item.at("side").asString();
            d.targetDollars = std::max(0.0, item.at("target_dollars").asDouble(0.0));
            d.reason = item.at("reason").asString();
            out.push_back(std::move(d));
        }
    } catch (...) {
        return {};
    }
    return out;
}

LlmGateResult LlmGate::evaluateShortlist(
    const std::vector<EvaluationRecord>& shortlist,
    const std::map<std::string, std::vector<Headline>>& newsByTicker,
    const LedgerState& ledger,
    const std::vector<PositionRecord>& openPositions,
    int64_t nowUnix,
    const std::map<std::string, std::string>* exchangeByTicker,
    const NewsPromptLimits& newsLimits,
    const std::map<std::string, OptionsSnapshot>* optionsByTicker,
    const std::map<std::string, std::vector<AlgoScoreSummary>>* algoScoresByTicker) {
    LlmGateResult result;
    if (shortlist.empty() || clients_.empty()) {
        return result;
    }

    const int64_t effectiveNow = nowUnix > 0 ? nowUnix : nowUnixSeconds();
    const std::string userPrompt =
        PromptBuilder::buildShortlistPrompt(
            shortlist, newsByTicker, ledger, openPositions,
            effectiveNow, exchangeByTicker, newsLimits, optionsByTicker, algoScoresByTicker);
    const std::string sysPrompt = PromptBuilder::systemPrompt();

    std::vector<std::vector<LlmDecision>> parsedPerClient;
    std::string providerNames;

    if (mode_ == "critic" && clients_.size() >= 2) {
        auto r1 = clients_[0]->complete(sysPrompt, userPrompt);
        result.rawResponses.push_back(r1);
        providerNames = clients_[0]->providerName();
        if (r1.ok) parsedPerClient.push_back(parseDecisions(r1.text));

        // Run all remaining enabled models (clients_[1..N-1]) as skeptical critics.
        std::string criticInput = userPrompt + "\nPRIMARY PROPOSALS:\n" + r1.text;
        for (size_t i = 1; i < clients_.size(); ++i) {
            auto rc = clients_[i]->complete(PromptBuilder::criticSystemPrompt(), criticInput);
            result.rawResponses.push_back(rc);
            providerNames += "," + clients_[i]->providerName();
            if (rc.ok) parsedPerClient.push_back(parseDecisions(rc.text));
        }
    } else if (mode_ == "consensus") {
        for (size_t i = 0; i < clients_.size(); ++i) {
            if (i > 0) providerNames += ",";
            providerNames += clients_[i]->providerName();
            auto r = clients_[i]->complete(sysPrompt, userPrompt);
            result.rawResponses.push_back(r);
            if (r.ok) parsedPerClient.push_back(parseDecisions(r.text));
        }
    } else {
        providerNames = clients_[0]->providerName();
        auto r = clients_[0]->complete(sysPrompt, userPrompt);
        result.rawResponses.push_back(r);
        if (r.ok) parsedPerClient.push_back(parseDecisions(r.text));
    }

    // Resolve approved proposals
    if (!parsedPerClient.empty()) {
        const auto& baseDecisions = parsedPerClient[0];
        for (const auto& d : baseDecisions) {
            if (d.decision != "approve" || d.side == "hold") continue;

            bool approvedByAll = true;
            std::vector<std::string> approvals = {clients_[0]->providerName()};
            if ((mode_ == "consensus" || mode_ == "critic") &&
                parsedPerClient.size() == clients_.size() && parsedPerClient.size() > 1) {
                for (size_t k = 1; k < parsedPerClient.size(); ++k) {
                    auto it = std::find_if(parsedPerClient[k].begin(), parsedPerClient[k].end(),
                                           [&](const LlmDecision& other) {
                                               return other.ticker == d.ticker &&
                                                      other.decision == "approve";
                                           });
                    if (it == parsedPerClient[k].end()) {
                        approvedByAll = false;
                        break;
                    }
                    approvals.push_back(clients_[std::min(k, clients_.size() - 1)]->providerName());
                }
            } else if ((mode_ == "consensus" || mode_ == "critic") && clients_.size() > 1) {
                // One required provider failed -> fail safe (do not approve).
                approvedByAll = false;
            }

            if (approvedByAll) {
                OrderProposal prop;
                prop.ticker = d.ticker;
                prop.side = d.side;
                prop.targetDollars = d.targetDollars;
                prop.reason = d.reason;
                prop.llmApprovals = std::move(approvals);
                result.proposals.push_back(std::move(prop));
            }
        }
    }

    if (auditRepo_) {
        JsonValue::Array respArr;
        for (const auto& r : result.rawResponses) {
            JsonValue obj;
            obj["provider"] = r.provider;
            obj["ok"] = r.ok;
            obj["text"] = r.text;
            obj["error"] = r.error;
            respArr.push_back(std::move(obj));
        }

        JsonValue::Array decArr;
        for (const auto& p : result.proposals) {
            JsonValue obj;
            obj["ticker"] = p.ticker;
            obj["side"] = p.side;
            obj["target_dollars"] = p.targetDollars;
            obj["reason"] = p.reason;
            decArr.push_back(std::move(obj));
        }

        LlmRunRecord audit;
        audit.runTime = nowUnixSeconds();
        audit.mode = mode_;
        audit.providers = providerNames;
        audit.promptText = userPrompt;
        audit.responsesJson = JsonValue(std::move(respArr)).dump(false);
        audit.decisionsJson = JsonValue(std::move(decArr)).dump(false);
        audit.cashSnapshot = ledger.cashAvailable;
        result.auditRunId = auditRepo_->insertRun(audit);
    }

    return result;
}

}  // namespace quantariat
