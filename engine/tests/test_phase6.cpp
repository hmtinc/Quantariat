#include "core/Config.hpp"
#include "core/Json.hpp"
#include "publish/GitSitePublisher.hpp"
#include "publish/SnapshotBuilder.hpp"
#include "storage/Repositories.hpp"
#include "storage/SqliteDatabase.hpp"

#include <filesystem>
#include <fstream>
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

void testSnapshotAllowlistAndDryRunPublish() {
    auto dir = std::filesystem::temp_directory_path() / "quantariat_test_p6_publish";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);

    quantariat::Config cfg;
    cfg.dataDir = (dir / "data").string();
    cfg.gitRepoPath = (dir / "site").string();
    cfg.publishSubfolder = "quantariat";

    // Create a mock web/index.html alongside a fake config file so auto-copy resolves it.
    std::filesystem::create_directories(dir / "repo" / "configs", ec);
    std::filesystem::create_directories(dir / "repo" / "web", ec);
    {
        std::ofstream(dir / "repo" / "web" / "index.html") << "<html>template</html>";
    }
    cfg.loadedFrom = (dir / "repo" / "configs" / "default.toml").string();

    quantariat::SqliteDatabase db(cfg.databasePath());
    db.initSchema(5000.0, "paper");
    quantariat::UniverseRepo uRepo(db);
    uRepo.upsert({"NVDA", "NASDAQ", quantariat::TickerTier::Hot, 1e10, true, 100});
    quantariat::EvalRepo eRepo(db);
    eRepo.insert("NVDA", 200, "month_dip.R", 72.0, 0.85, "long", 0.0, 0.0, 0.0, 0.0, 0.0, "dip");
    eRepo.insert("NVDA", 200, "ibs_rsi2.R", 54.0, 0.80, "long", 0.0, 0.0, 0.0, 0.0, 0.0, "oversold");
    eRepo.insert("NVDA", 200, "combined", 67.2, 0.9, "STRONG_BUY", 1.0, 0.02, 5.0, 1.0, 0.75, "ok");

    auto files = quantariat::SnapshotBuilder::buildAllowlistedJson(db, cfg);
    CHECK(files.count("status.json") == 1);
    auto statusJson = quantariat::JsonValue::parse(files.at("status.json"));
    CHECK(!statusJson.at("build_id").asString().empty());
    CHECK(!statusJson.at("build_time").asString().empty());
    CHECK(files.count("portfolio.json") == 1);
    CHECK(files.count("evaluated.json") == 1);
    auto evalJson = quantariat::JsonValue::parse(files.at("evaluated.json"));
    CHECK(evalJson.asArray().size() == 1);
    CHECK(evalJson.asArray()[0].at("algo_scores").asArray().size() == 2);
    CHECK(evalJson.asArray()[0].at("algo_scores").asArray()[0].at("algo").asString() == "month_dip.R");
    CHECK(files.count("trades.json") == 1);
    CHECK(files.count("llm_log.json") == 1);
    CHECK(files.count("news_highlights.json") == 1);

    auto portfolioJson = quantariat::JsonValue::parse(files.at("portfolio.json"));
    CHECK(portfolioJson.contains("realized_pnl"));
    CHECK(portfolioJson.contains("unrealized_pnl"));
    CHECK(portfolioJson.contains("total_pnl"));
    CHECK(portfolioJson.contains("invested_value"));
    CHECK(portfolioJson.at("base_currency").asString() == "CAD");
    CHECK(portfolioJson.at("usd_cad_rate").asDouble() > 0.0);

    for (const auto& [name, content] : files) {
        CHECK(!quantariat::SnapshotBuilder::containsForbiddenSecretKey(content));
    }
    CHECK(quantariat::SnapshotBuilder::containsForbiddenSecretKey("{\"GEMINI_API_KEY\":\"abc\"}"));

    quantariat::GitSitePublisher pub;
    auto dry = pub.publishSnapshot(db, cfg, true);
    CHECK(dry.ok);
    CHECK(!dry.pushed);
    CHECK(dry.filesWritten == 6);
    CHECK(std::filesystem::exists(dir / "site" / "quantariat" / "data" / "status.json"));
    auto destIndex = dir / "site" / "quantariat" / "index.html";
    CHECK(std::filesystem::exists(destIndex));

    // Subsequent publish ALWAYS overwrites index.html with latest build template
    {
        std::ofstream(destIndex) << "<html>old-build</html>";
    }
    (void)pub.publishSnapshot(db, cfg, true);
    {
        std::ifstream in(destIndex);
        std::string contents((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        CHECK(contents == "<html>template</html>");
    }

    int gitCalls = 0;
    quantariat::GitSitePublisher mockPub([&](const std::string& cmd) {
        ++gitCalls;
        if (cmd.find("diff --cached --quiet") != std::string::npos) {
            return std::make_pair(1, std::string(""));  // changes staged
        }
        return std::make_pair(0, std::string("ok"));
    });
    auto live = mockPub.publishSnapshot(db, cfg, false);
    CHECK(live.ok);
    CHECK(live.pushed);
    CHECK(gitCalls == 4);

    std::filesystem::remove_all(dir, ec);
}

}  // namespace

int main() {
    runTest("SnapshotAllowlistAndDryRunPublish", testSnapshotAllowlistAndDryRunPublish);
    std::cout << "\nPhase 6 unit test summary: " << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
