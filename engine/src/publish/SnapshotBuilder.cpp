#include "publish/SnapshotBuilder.hpp"

#include "backtest/ValidationReport.hpp"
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

double SnapshotBuilder::resolveUsdCadRate(SqliteDatabase& db, double explicitRate) {
    if (explicitRate > 0.0) return explicitRate;
    BarRepo bRepo(db);
    auto fxBars = bRepo.getRecent("CAD=X", "1d", 1);
    if (!fxBars.empty() && fxBars.back().c > 0.0) {
        return fxBars.back().c;
    }
    return 1.40;  // Sensible fallback if CAD=X hasn't been fetched yet
}

std::map<std::string, std::string> SnapshotBuilder::buildAllowlistedJson(SqliteDatabase& db,
                                                                         const Config& cfg,
                                                                         double usdCadRate) {
    std::map<std::string, std::string> files;
    const int64_t now = nowUnixSeconds();
    const double fxRate = resolveUsdCadRate(db, usdCadRate);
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

    // 2. portfolio.json (with realized & unrealized PnL mark-to-market)
    {
        LedgerRepo lRepo(db);
        BarRepo bRepo(db);
        auto trades = lRepo.listRecentTrades(5000);
        std::reverse(trades.begin(), trades.end());
        auto val = ValidationReport::compute(trades);

        double totalMarketValue = 0.0;
        double totalUnrealized = 0.0;
        JsonValue::Array posArr;
        for (const auto& p : lRepo.listOpenPositions()) {
            const bool isCadStock = p.ticker.size() > 3 && p.ticker.substr(p.ticker.size() - 3) == ".TO";
            const double toCad = isCadStock ? 1.0 : fxRate;
            double currentPx = p.avgEntry / toCad;
            auto bars = bRepo.getRecent(p.ticker, "1d", 1);
            if (!bars.empty() && bars.back().c > 0.0) {
                currentPx = bars.back().c;
            }
            double currentPxCad = currentPx * toCad;
            double marketValCad = p.qty * currentPxCad;
            double unrealizedCad = p.qty * (currentPxCad - p.avgEntry);
            totalMarketValue += marketValCad;
            totalUnrealized += unrealizedCad;

            double heldHours = std::max(0.0, static_cast<double>(now - p.openedAt) / 3600.0);
            double minHoldRem = std::max(0.0, static_cast<double>(cfg.minHoldHours) - heldHours);
            double maxHoldRem = std::max(0.0, static_cast<double>(cfg.maxHoldHours) - heldHours);

            JsonValue obj;
            obj["ticker"] = p.ticker;
            obj["currency"] = isCadStock ? "CAD" : "USD";
            obj["broker"] = p.broker;
            obj["qty"] = p.qty;
            obj["avg_entry"] = p.avgEntry;
            obj["current_price"] = currentPxCad;
            obj["current_price_native"] = currentPx;
            obj["market_value"] = marketValCad;
            obj["unrealized_pnl"] = unrealizedCad;
            obj["opened_at"] = p.openedAt;
            obj["held_hours"] = heldHours;
            obj["min_hold_remaining_hours"] = minHoldRem;
            obj["max_hold_remaining_hours"] = maxHoldRem;
            obj["stop_price"] = p.stopPrice;
            obj["target_price"] = p.targetPrice;
            posArr.push_back(std::move(obj));
        }

        double markToMarketEquity = sum.ledger.cashAvailable + totalMarketValue;
        JsonValue j;
        j["updated_at"] = formatUtcIso8601(now);
        j["active_mode"] = sum.ledger.activeMode;
        j["base_currency"] = "CAD";
        j["usd_cad_rate"] = fxRate;
        j["min_hold_hours"] = cfg.minHoldHours;
        j["max_hold_hours"] = cfg.maxHoldHours;
        j["cash_available"] = sum.ledger.cashAvailable;
        j["invested_value"] = totalMarketValue;
        j["equity_total"] = markToMarketEquity;
        j["realized_pnl"] = val.netPnl;
        j["gross_realized_pnl"] = val.grossPnl;
        j["total_fees"] = val.totalFees;
        j["unrealized_pnl"] = totalUnrealized;
        j["total_pnl"] = val.netPnl + totalUnrealized;
        j["win_rate"] = val.winRate;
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

    // 6. news_highlights.json (general macro [MARKET] headlines only)
    {
        NewsRepo nRepo(db);
        JsonValue::Array arr;
        for (const auto& h : nRepo.listRecent("MARKET", 10)) {
            JsonValue obj;
            obj["source"] = h.source;
            obj["title"] = h.title;
            obj["url"] = h.url;
            obj["published_at"] = h.publishedAt;
            arr.push_back(std::move(obj));
        }
        files["news_highlights.json"] = JsonValue(std::move(arr)).dump(true);
    }

    return files;
}

}  // namespace quantariat
