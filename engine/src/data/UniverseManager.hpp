#pragma once

#include "core/Config.hpp"
#include "data/MarketData.hpp"

#include <string>
#include <vector>

namespace quantariat {

class UniverseManager {
public:
    explicit UniverseManager(const Config& cfg);

    // Filters candidates by basic tradability (no warrants/units/OTC suffixes, min price, min dollar vol).
    bool isTradable(const std::string& ticker, double lastPrice, double avgDollarVol) const;

    // Assigns Hot / Warm / Cold tiers based on liquidity, open positions, and daily movers.
    std::vector<UniverseEntry> assignTiers(const std::vector<UniverseEntry>& candidates,
                                           const std::vector<std::string>& openPositions,
                                           const std::vector<std::string>& movers) const;

    // Seed baseline liquid US + TSX list (reads default_tickers.csv if available).
    static std::vector<UniverseEntry> seedBaselineUniverse(bool includeTsx = true,
                                                           const std::string& csvPath = "");

    // Parses CSV text with optional header (ticker[,exchange[,tier[,avg_dollar_vol]]]).
    static std::vector<UniverseEntry> parseCsv(const std::string& csvText,
                                               bool includeTsx = true);

    static std::vector<UniverseEntry> loadFromCsvFile(const std::string& path,
                                                      bool includeTsx = true);

    static std::string readSourceMode(const Config& cfg);
    static void saveSourceMode(const Config& cfg, const std::string& mode);
    static std::string resolvePresetCsvPath(const Config& cfg, const std::string& preset);

private:
    Config cfg_;
};

}  // namespace quantariat
