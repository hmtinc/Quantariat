#include "backtest/ValidationReport.hpp"
#include "broker/BrokerReconciler.hpp"
#include "broker/PaperBroker.hpp"
#include "broker/PaperTradeExecutor.hpp"
#include "signal/RiskGuardrails.hpp"
#include "storage/Repositories.hpp"
#include "storage/SqliteDatabase.hpp"

#include <cmath>
#include <filesystem>
#include <functional>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>

namespace {

int gPassed = 0;
int gFailed = 0;

struct TestFailure : std::runtime_error {
    using std::runtime_error::runtime_error;
};

#define CHECK(expr)                                                                 \
    do {                                                                            \
        if (!(expr)) {                                                              \
            std::ostringstream _oss;                                                \
            _oss << __FILE__ << ":" << __LINE__ << " CHECK failed: " #expr;         \
            throw TestFailure(_oss.str());                                          \
        }                                                                           \
    } while (0)

#define CHECK_NEAR(a, b, eps)                                                       \
    do {                                                                            \
        double _va = (a);                                                           \
        double _vb = (b);                                                           \
        if (std::fabs(_va - _vb) > (eps)) {                                         \
            std::ostringstream _oss;                                                \
            _oss << __FILE__ << ":" << __LINE__ << " CHECK_NEAR failed: "           \
                 << _va << " vs " << _vb;                                           \
            throw TestFailure(_oss.str());                                          \
        }                                                                           \
    } while (0)

void runTest(const std::string& name, const std::function<void()>& fn) {
    try {
        fn();
        ++gPassed;
        std::cout << "[PASS] " << name << "\n";
    } catch (const std::exception& ex) {
        ++gFailed;
        std::cerr << "[FAIL] " << name << " — " << ex.what() << "\n";
    }
}

void testBrokerReconcilerAndValidationReport() {
    auto dir = std::filesystem::temp_directory_path() / "quantariat_test_p7";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);

    quantariat::SqliteDatabase db((dir / "p7.db").string());
    db.initSchema(5000.0, "paper");
    quantariat::LedgerRepo lRepo(db);

    auto rOk = quantariat::BrokerReconciler::syncDaily(lRepo, 5000.25, 1000);
    CHECK(rOk.ok);
    CHECK_NEAR(rOk.drift, 0.25, 1e-6);

    auto rDrift = quantariat::BrokerReconciler::syncDaily(lRepo, 4950.0, 2000);
    CHECK(!rDrift.ok);
    CHECK_NEAR(rDrift.drift, -50.0, 1e-6);
    CHECK(rDrift.note.find("DRIFT DETECTED") != std::string::npos);

    auto saved = lRepo.getState();
    CHECK(saved.lastBrokerSyncAt == 2000);
    CHECK_NEAR(saved.lastSyncDrift, -50.0, 1e-6);

    std::vector<quantariat::FillRecord> fills = {
        {100, "AAPL", "buy",  "paper", 5.0, 100.0, 0.50, true},
        {200, "AAPL", "sell", "paper", 5.0, 110.0, 0.55, true},
        {300, "NVDA", "buy",  "paper", 2.0, 120.0, 0.24, true},
        {400, "NVDA", "sell", "paper", 2.0, 115.0, 0.23, true}
    };
    auto summary = quantariat::ValidationReport::compute(fills);
    CHECK(summary.totalTrades == 4);
    CHECK(summary.roundTrips == 2);
    CHECK(summary.winningRoundTrips == 1);
    CHECK_NEAR(summary.winRate, 0.5, 1e-6);
    CHECK_NEAR(summary.grossPnl, 40.0, 1e-6);
    CHECK_NEAR(summary.totalFees, 1.52, 1e-6);
    CHECK_NEAR(summary.netPnl, 38.48, 1e-6);

    auto txt = quantariat::ValidationReport::formatText(summary);
    CHECK(txt.find("Net PnL:") != std::string::npos);

    std::filesystem::remove_all(dir, ec);
}

void testPaperTradeExecutorEndToEnd() {
    auto dir = std::filesystem::temp_directory_path() / "quantariat_test_p7_exec";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);

    quantariat::SqliteDatabase db((dir / "exec.db").string());
    db.initSchema(5000.0, "paper");
    quantariat::UniverseRepo uRepo(db);
    uRepo.upsert({"NVDA", "NASDAQ", quantariat::TickerTier::Hot, 1e10, true, 100});
    uRepo.upsert({"OLD", "NYSE", quantariat::TickerTier::Hot, 1e9, true, 100});

    quantariat::LedgerRepo lRepo(db);
    // Open an aged position exceeding 72h max hold
    lRepo.openPosition({0, "OLD", "paper", 2.0, 100.0, 1000, 90.0, 120.0, "open"});

    quantariat::PaperBroker broker(lRepo, 10.0, [](const std::string& t) {
        return quantariat::Quote{t, 100.0, 99.9, 100.1, 1000 + 80 * 3600};
    });
    quantariat::GuardrailConfig gCfg;
    gCfg.maxPctPerStock = 0.10;
    gCfg.minOrderDollars = 250.0;
    gCfg.maxHoldHours = 72;
    quantariat::RiskGuardrails guardrails(gCfg);

    quantariat::EvaluationRecord eval;
    eval.ticker = "NVDA";
    eval.gkyzVol = 0.02;

    quantariat::OrderProposal buyNvda{"NVDA", "buy", 500.0, "approved", {"agy"}};
    quantariat::OrderProposal dupNvda{"NVDA", "buy", 500.0, "duplicate", {"agy"}};

    auto summary = quantariat::PaperTradeExecutor::execute(
        {buyNvda, dupNvda}, {eval}, lRepo, broker, guardrails, 1000 + 80 * 3600);
    CHECK(summary.sells == 1);   // OLD auto-exited via max_hold
    CHECK(summary.buys == 1);    // NVDA bought once
    CHECK(summary.skipped == 1); // duplicate NVDA skipped
    CHECK(lRepo.listOpenPositions().size() == 1);
    CHECK(lRepo.listOpenPositions()[0].ticker == "NVDA");

    std::filesystem::remove_all(dir, ec);
}

}  // namespace

int main() {
    runTest("BrokerReconcilerAndValidationReport", testBrokerReconcilerAndValidationReport);
    runTest("PaperTradeExecutorEndToEnd", testPaperTradeExecutorEndToEnd);
    std::cout << "\nPhase 7 unit test summary: " << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
