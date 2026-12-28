#include "publish/SnapshotBuilder.hpp"

#include "core/Clock.hpp"
#include "core/Json.hpp"
#include "storage/Repositories.hpp"

#include <algorithm>
#include <cctype>
#include <vector>

namespace quantariat {

bool SnapshotBuilder::containsForbiddenSecretKey(const std::string& jsonText) {
    std::string upper = jsonText;
    std::transform(upper.begin(), upper.end(), upper.begin(),
                   [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    const std::vector<std::string> forbidden = {
        "GEMINI_API_KEY",
        "ANTHROPIC_API_KEY",
        "IBKR_API_KEY",
        "QUESTRADE_REFRESH_TOKEN",
        "ALPACA_SECRET_KEY",
        "SECRET_KEY",
        "API_KEY",
        "REFRESH_TOKEN",
        "PASSWORD"
    };
    for (const auto& f : forbidden) {
        if (upper.find(f) != std::string::npos) return true;
    }
    return false;
}

std::map<std::string, std::string> SnapshotBuilder::buildAllowlistedJson(SqliteDatabase& db,
                                                                         const Config& cfg) {
    std::map<std::string, std::string> files;
    const int64_t now = nowUnixSeconds();
    auto sum = db.summary();

    // 1. status.json
    {
        JsonValue j;
        j["updated_at"] = formatUtcIso8601(now);
        j["updated_unix"] = now;
        j["broker_mode"] = sum.ledger.activeMode;
        j["universe_count"] = sum.universeCount;
        j["evaluation_count"] = sum.evaluationCount;
        j["open_positions"] = sum.openPositionCount;
        j["trades_count"] = sum.tradeCount;
        j["llm_mode"] = cfg.llmMode;
        files["status.json"] = j.dump(true);
    }

    // 2. portfolio.json
    {
        LedgerRepo lRepo(db);
        JsonValue::Array posArr;
        for (const auto& p : lRepo.listOpenPositions()) {
            JsonValue obj;
            obj["ticker"] = p.ticker;
            obj["broker"] = p.broker;
            obj["qty"] = p.qty;
            obj["avg_entry"] = p.avgEntry;
            obj["opened_at"] = p.openedAt;
            obj["stop_price"] = p.stopPrice;
            obj["target_price"] = p.targetPrice;
            posArr.push_back(std::move(obj));
        }
        JsonValue j;
        j["updated_at"] = formatUtcIso8601(now);
        j["active_mode"] = sum.ledger.activeMode;
        j["cash_available"] = sum.ledger.cashAvailable;
        j["equity_total"] = sum.ledger.equityTotal;
        j["positions"] = std::move(posArr);
        files["portfolio.json"] = j.dump(true);
    }

    // 3. evaluated.json
    {
        EvalRepo eRepo(db);
        JsonValue::Array arr;
        for (const auto& e : eRepo.listLatestCombined(100)) {
            JsonValue obj;
            obj["ticker"] = e.ticker;
            obj["eval_time"] = e.evalTime;
            obj["score"] = e.score;
            obj["verdict"] = e.verdict;
            obj["consensus_pct"] = e.consensusPct;
            obj["gkyz_vol"] = e.gkyzVol;
            obj["ou_half_life"] = e.ouHalfLife;
            obj["amihud_shock"] = e.amihudShock;
            obj["perm_entropy"] = e.permEntropy;
            obj["note"] = e.note;
            arr.push_back(std::move(obj));
        }
        files["evaluated.json"] = JsonValue(std::move(arr)).dump(true);
    }

    // 4. trades.json (explicitly tagged with broker / is_paper)
    {
        LedgerRepo lRepo(db);
        JsonValue::Array arr;
        for (const auto& t : lRepo.listRecentTrades(100)) {
            JsonValue obj;
            obj["t"] = t.t;
            obj["ticker"] = t.ticker;
            obj["side"] = t.side;
            obj["broker"] = t.isPaper ? "paper" : t.broker;
            obj["is_paper"] = t.isPaper;
            obj["qty"] = t.qty;
            obj["price"] = t.price;
            obj["fee"] = t.fee;
            arr.push_back(std::move(obj));
        }
        files["trades.json"] = JsonValue(std::move(arr)).dump(true);
    }

    // 5. llm_log.json (public-safe summary: mode, providers, decisions, timestamp — no raw prompts)
    {
        LlmAuditRepo aRepo(db);
        JsonValue::Array arr;
        for (const auto& r : aRepo.listRecent(25)) {
            JsonValue obj;
            obj["run_time"] = r.runTime;
            obj["mode"] = r.mode;
            obj["providers"] = r.providers;
            obj["decisions_json"] = r.decisionsJson;
            obj["cash_snapshot"] = r.cashSnapshot;
            arr.push_back(std::move(obj));
        }
        files["llm_log.json"] = JsonValue(std::move(arr)).dump(true);
    }

    return files;
}

}  // namespace quantariat
