#include "algos/RRuntimeCheck.hpp"
#include "core/Clock.hpp"
#include "core/Config.hpp"
#include "core/Logger.hpp"
#include "core/SecretsStore.hpp"
#include "storage/SqliteDatabase.hpp"

#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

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

std::filesystem::path makeTempDir(const std::string& suffix) {
    auto dir = std::filesystem::temp_directory_path() / ("quantariat_test_" + suffix);
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir, ec);
    return dir;
}

void testClockFormatting() {
    CHECK(quantariat::formatUtcIso8601(0) == "1970-01-01T00:00:00Z");
    CHECK(quantariat::nowUnixSeconds() > 1700000000);
}

void testConfigParsing() {
    auto dir = makeTempDir("config");
    auto cfgPath = dir / "test.toml";
    {
        std::ofstream out(cfgPath);
        out << "# top comment\n"
            << "[general]\n"
            << "data_dir = \"/tmp/qdata\" # inline comment\n"
            << "log_level = \"debug\"\n\n"
            << "[universe]\n"
            << "include_tsx = false\n"
            << "tsx_max_symbols = 250\n\n"
            << "[risk]\n"
            << "starting_cash = 12345.50\n"
            << "max_pct_per_stock = 0.08\n"
            << "min_order_dollars = 300.0\n\n"
            << "[llm]\n"
            << "mode = \"consensus\"\n"
            << "enabled_providers = [\"gemini\", \"claude\"]\n";
    }

    auto cfg = quantariat::Config::loadFromFile(cfgPath.string());
    CHECK(cfg.dataDir == "/tmp/qdata");
    CHECK(cfg.logLevel == "debug");
    CHECK(cfg.includeTsx == false);
    CHECK(cfg.tsxMaxSymbols == 250);
    CHECK_NEAR(cfg.startingCash, 12345.50, 1e-6);
    CHECK_NEAR(cfg.maxPctPerStock, 0.08, 1e-6);
    CHECK_NEAR(cfg.minOrderDollars, 300.0, 1e-6);
    CHECK(cfg.llmMode == "consensus");
    CHECK(cfg.enabledProviders.size() == 2);
    CHECK(cfg.enabledProviders[0] == "gemini");
    CHECK(cfg.enabledProviders[1] == "claude");
    CHECK(cfg.resolvedDataDir() == "/tmp/qdata");
    CHECK(cfg.databasePath() == "/tmp/qdata/quantariat.db");
    CHECK(cfg.logsDir() == "/tmp/qdata/logs");

    // Missing file throws
    bool threw = false;
    try {
        (void)quantariat::Config::loadFromFile((dir / "missing.toml").string());
    } catch (const std::exception&) {
        threw = true;
    }
    CHECK(threw);

    // Persisted JSON overrides inside data_dir are reloaded automatically
    auto overrideDir = makeTempDir("config_overrides");
    {
        std::ofstream(overrideDir / "publish_config.json")
            << "{\"publish_enabled\":true,\"git_repo_path\":\"/tmp/gh\",\"publish_subfolder\":\"q\"}";
        std::ofstream(overrideDir / "risk_config.json")
            << "{\"max_pct_per_stock\":0.2,\"min_order_dollars\":400,\"max_hold_hours\":96,\"paper_slippage_bps\":25,\"include_tsx\":false}";
        std::ofstream(overrideDir / "llm_config.json")
            << "{\"agy_enabled\":false,\"agy_path\":\"/bin/agy\",\"claude_enabled\":true,\"claude_path\":\"/bin/claude\",\"llm_mode\":\"critic\",\"primary_provider\":\"claude\"}";
    }
    auto cfgOvPath = dir / "ov.toml";
    {
        std::ofstream(cfgOvPath) << "[general]\ndata_dir = \"" << overrideDir.string() << "\"\n";
    }
    auto cfgOv = quantariat::Config::loadFromFile(cfgOvPath.string());
    CHECK(cfgOv.publishEnabled == true);
    CHECK(cfgOv.gitRepoPath == "/tmp/gh");
    CHECK(cfgOv.publishSubfolder == "q");
    CHECK_NEAR(cfgOv.maxPctPerStock, 0.2, 1e-6);
    CHECK(cfgOv.maxHoldHours == 96);
    CHECK(cfgOv.includeTsx == false);
    CHECK(cfgOv.agyEnabled == false);
    CHECK(cfgOv.claudeEnabled == true);
    CHECK(cfgOv.llmMode == "critic");
    {
        std::error_code ecOv;
        std::filesystem::remove_all(overrideDir, ecOv);
    }

    // Malformed line throws
    auto badPath = dir / "bad.toml";
    {
        std::ofstream out(badPath);
        out << "not_a_key_value_line\n";
    }
    threw = false;
    try {
        (void)quantariat::Config::loadFromFile(badPath.string());
    } catch (const std::exception&) {
        threw = true;
    }
    CHECK(threw);

    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

void testLoggerJsonLinesAndFiltering() {
    auto dir = makeTempDir("logger");
    quantariat::Logger logger(dir.string(), quantariat::LogLevel::Info);
    logger.debug("unit", "should be filtered");
    logger.info("unit", "hello \"world\"\nline2");

    std::ifstream in(logger.logFilePath());
    CHECK(in.is_open());
    std::vector<std::string> lines;
    std::string line;
    while (std::getline(in, line)) {
        lines.push_back(line);
    }

    CHECK(lines.size() == 1);
    CHECK(lines[0].find("\"level\":\"INFO\"") != std::string::npos);
    CHECK(lines[0].find("\"component\":\"unit\"") != std::string::npos);
    CHECK(lines[0].find("hello \\\"world\\\"\\nline2") != std::string::npos);

    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

void testSecretsEnvPrecedence() {
    const char* key = "QUANTARIAT_UNIT_TEST_SECRET";
    quantariat::SecretsStore store("com.quantariat.unittest");
    CHECK(::setenv(key, "test-value-123", 1) == 0);
    CHECK(store.hasSecret(key));
    auto val = store.getSecret(key);
    CHECK(val.has_value());
    CHECK(*val == "test-value-123");
    CHECK(::unsetenv(key) == 0);
}

void testSqliteSchemaAndTransactions() {
    auto dir = makeTempDir("sqlite");
    auto dbPath = (dir / "test.db").string();

    quantariat::SqliteDatabase db(dbPath);
    db.initSchema(5000.0, "paper");
    // Idempotent second init should not overwrite existing ledger_state
    db.initSchema(9999.0, "ibkr");

    auto summary = db.summary();
    CHECK(summary.ledger.activeMode == "paper");
    CHECK_NEAR(summary.ledger.cashAvailable, 5000.0, 1e-6);
    CHECK_NEAR(summary.ledger.equityTotal, 5000.0, 1e-6);
    CHECK(summary.universeCount == 0);
    CHECK(summary.barCount == 0);
    CHECK(summary.newsCount == 0);
    CHECK(summary.evaluationCount == 0);
    CHECK(summary.llmRunCount == 0);
    CHECK(summary.openPositionCount == 0);
    CHECK(summary.tradeCount == 0);
    CHECK(summary.jobCount == 0);

    // Transaction commit
    db.transaction([&]() {
        db.exec("INSERT INTO universe (ticker, exchange, tier, avg_dollar_vol, active, last_polled_at) "
                "VALUES ('AAPL', 'NASDAQ', 'hot', 5000000000, 1, 1000);");
    });
    CHECK(db.countRows("universe") == 1);

    // Transaction rollback
    bool threw = false;
    try {
        db.transaction([&]() {
            db.exec("INSERT INTO universe (ticker, exchange, tier, avg_dollar_vol, active, last_polled_at) "
                    "VALUES ('MSFT', 'NASDAQ', 'hot', 4000000000, 1, 1000);");
            throw std::runtime_error("force rollback");
        });
    } catch (const std::exception&) {
        threw = true;
    }
    CHECK(threw);
    CHECK(db.countRows("universe") == 1);

    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

void testRRuntimeCheck() {
    auto missing = quantariat::RRuntimeCheck::check("/nonexistent/quantariat_missing_rscript");
    CHECK(!missing.ok);
    CHECK(!missing.error.empty());

    auto found = quantariat::RRuntimeCheck::check("Rscript");
    CHECK(found.ok);
    CHECK(!found.version.empty());
}

}  // namespace

int main() {
    runTest("ClockFormatting", testClockFormatting);
    runTest("ConfigParsing", testConfigParsing);
    runTest("LoggerJsonLinesAndFiltering", testLoggerJsonLinesAndFiltering);
    runTest("SecretsEnvPrecedence", testSecretsEnvPrecedence);
    runTest("SqliteSchemaAndTransactions", testSqliteSchemaAndTransactions);
    runTest("RRuntimeCheck", testRRuntimeCheck);

    std::cout << "\nUnit test summary: " << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
