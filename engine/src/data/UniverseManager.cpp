#include "data/UniverseManager.hpp"

#include "core/Json.hpp"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>

namespace quantariat {

UniverseManager::UniverseManager(const Config& cfg) : cfg_(cfg) {}

bool UniverseManager::isTradable(const std::string& ticker,
                                 double lastPrice,
                                 double avgDollarVol) const {
    if (ticker.empty()) return false;
    if (lastPrice < cfg_.minPrice) return false;
    if (avgDollarVol < cfg_.minAvgDollarVol) return false;

    // Drop TSX if disabled
    bool isTsx = ticker.size() > 3 && ticker.substr(ticker.size() - 3) == ".TO";
    if (isTsx && !cfg_.includeTsx) return false;

    // Filter out obvious warrants/units/preferreds
    if (ticker.find('-') != std::string::npos || ticker.find('=') != std::string::npos ||
        ticker.find('^') != std::string::npos) {
        return false;
    }
    return true;
}

std::vector<UniverseEntry> UniverseManager::assignTiers(
    const std::vector<UniverseEntry>& candidates,
    const std::vector<std::string>& openPositions,
    const std::vector<std::string>& movers) const {
    std::set<std::string> hotSet(openPositions.begin(), openPositions.end());
    hotSet.insert(movers.begin(), movers.end());

    std::vector<UniverseEntry> sorted = candidates;
    std::sort(sorted.begin(), sorted.end(),
              [](const UniverseEntry& a, const UniverseEntry& b) {
                  return a.avgDollarVol > b.avgDollarVol;
              });

    int tier1Count = 0;
    int tier2Count = 0;
    int tsxCount = 0;

    std::vector<UniverseEntry> result;
    result.reserve(sorted.size());

    for (auto entry : sorted) {
        if (!entry.active) continue;
        bool isTsx = entry.ticker.size() > 3 &&
                     entry.ticker.substr(entry.ticker.size() - 3) == ".TO";
        if (isTsx) {
            if (!cfg_.includeTsx || tsxCount >= cfg_.tsxMaxSymbols) continue;
            ++tsxCount;
        }

        if (hotSet.count(entry.ticker) && tier1Count < cfg_.tier1Max) {
            entry.tier = TickerTier::Hot;
            ++tier1Count;
        } else if (tier1Count < cfg_.tier1Max && tier1Count < 25) {
            entry.tier = TickerTier::Hot;
            ++tier1Count;
        } else if (tier2Count < cfg_.tier2Max) {
            entry.tier = TickerTier::Warm;
            ++tier2Count;
        } else {
            entry.tier = TickerTier::Cold;
        }
        result.push_back(std::move(entry));
    }

    return result;
}

namespace {

std::string trimCsv(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n\"");
    if (a == std::string::npos) return "";
    size_t b = s.find_last_not_of(" \t\r\n\"");
    return s.substr(a, b - a + 1);
}

std::string toUpperCsv(const std::string& s) {
    std::string out = s;
    std::transform(out.begin(), out.end(), out.begin(),
                   [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    return out;
}

std::string toLowerCsv(const std::string& s) {
    std::string out = s;
    std::transform(out.begin(), out.end(), out.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

}  // namespace

std::vector<UniverseEntry> UniverseManager::parseCsv(const std::string& csvText,
                                                     bool includeTsx) {
    std::vector<UniverseEntry> out;
    std::istringstream in(csvText);
    std::string line;
    bool checkedHeader = false;

    while (std::getline(in, line)) {
        std::string trimmed = trimCsv(line);
        if (trimmed.empty() || trimmed[0] == '#') continue;

        std::vector<std::string> cols;
        std::stringstream ss(line);
        std::string cell;
        while (std::getline(ss, cell, ',')) {
            cols.push_back(trimCsv(cell));
        }
        if (cols.empty()) continue;

        if (!checkedHeader) {
            checkedHeader = true;
            std::string firstLow = toLowerCsv(cols[0]);
            if (firstLow == "ticker" || firstLow == "symbol") {
                continue;
            }
        }

        std::string ticker = toUpperCsv(cols[0]);
        if (ticker.empty()) continue;

        bool isTsx = ticker.size() > 3 && ticker.substr(ticker.size() - 3) == ".TO";
        if (isTsx && !includeTsx) continue;

        std::string exchange = (cols.size() >= 2 && !cols[1].empty())
                                   ? toUpperCsv(cols[1])
                                   : (isTsx ? "TSX" : "NASDAQ");

        TickerTier tier = TickerTier::Warm;
        if (cols.size() >= 3 && !cols[2].empty()) {
            std::string tLow = toLowerCsv(cols[2]);
            if (tLow == "hot" || tLow == "1" || tLow == "tier1") tier = TickerTier::Hot;
            else if (tLow == "warm" || tLow == "2" || tLow == "tier2") tier = TickerTier::Warm;
            else tier = TickerTier::Cold;
        }

        double avgDollarVol = 10000000.0;
        if (cols.size() >= 4 && !cols[3].empty()) {
            try { avgDollarVol = std::stod(cols[3]); } catch (...) {}
        }

        out.push_back({ticker, exchange, tier, avgDollarVol, true, 0});
    }
    return out;
}

std::vector<UniverseEntry> UniverseManager::loadFromCsvFile(const std::string& path,
                                                            bool includeTsx) {
    std::ifstream in(path);
    if (!in.is_open()) return {};
    std::ostringstream oss;
    oss << in.rdbuf();
    return parseCsv(oss.str(), includeTsx);
}

std::string UniverseManager::readSourceMode(const Config& cfg) {
    auto p = std::filesystem::path(cfg.resolvedDataDir()) / "universe_config.json";
    if (!std::filesystem::exists(p)) return "limited";
    std::ifstream in(p);
    if (!in.is_open()) return "limited";
    std::ostringstream oss;
    oss << in.rdbuf();
    try {
        JsonValue j = JsonValue::parse(oss.str());
        std::string mode = j.at("source_mode").asString();
        if (mode == "full" || mode == "custom" || mode == "limited") return mode;
    } catch (...) {
    }
    return "limited";
}

void UniverseManager::saveSourceMode(const Config& cfg, const std::string& mode) {
    auto p = std::filesystem::path(cfg.resolvedDataDir()) / "universe_config.json";
    std::error_code ec;
    std::filesystem::create_directories(p.parent_path(), ec);
    JsonValue j;
    j["source_mode"] = mode;
    std::ofstream out(p, std::ios::trunc);
    if (out.is_open()) {
        out << j.dump(true) << "\n";
    }
}

std::string UniverseManager::resolvePresetCsvPath(const Config& cfg, const std::string& preset) {
    const std::string filename = (preset == "full") ? "full_list.csv" : "default_tickers.csv";
    std::vector<std::string> candidates;
    if (!cfg.loadedFrom.empty() && cfg.loadedFrom[0] != '<') {
        candidates.push_back((std::filesystem::path(cfg.loadedFrom).parent_path().parent_path() / filename).string());
    }
    candidates.push_back(filename);
    candidates.push_back("../" + filename);
    candidates.push_back("../../" + filename);
    for (const auto& c : candidates) {
        if (std::filesystem::exists(c)) return c;
    }
    return "";
}

std::vector<UniverseEntry> UniverseManager::seedBaselineUniverse(bool includeTsx,
                                                                 const std::string& csvPath) {
    std::vector<std::string> candidates;
    if (!csvPath.empty()) candidates.push_back(csvPath);
    candidates.push_back("default_tickers.csv");
    candidates.push_back("../default_tickers.csv");
    candidates.push_back("../../default_tickers.csv");
    for (const auto& p : candidates) {
        if (std::filesystem::exists(p)) {
            auto parsed = loadFromCsvFile(p, includeTsx);
            if (!parsed.empty()) return parsed;
        }
    }

    std::vector<UniverseEntry> list = {
        {"AAPL", "NASDAQ", TickerTier::Hot, 9.0e9, true, 0},
        {"MSFT", "NASDAQ", TickerTier::Hot, 7.5e9, true, 0},
        {"NVDA", "NASDAQ", TickerTier::Hot, 15.0e9, true, 0},
        {"AMZN", "NASDAQ", TickerTier::Hot, 6.0e9, true, 0},
        {"GOOGL", "NASDAQ", TickerTier::Hot, 4.5e9, true, 0},
        {"META", "NASDAQ", TickerTier::Hot, 5.2e9, true, 0},
        {"TSLA", "NASDAQ", TickerTier::Hot, 12.0e9, true, 0},
        {"AMD", "NASDAQ", TickerTier::Hot, 4.0e9, true, 0},
        {"JPM", "NYSE", TickerTier::Warm, 2.0e9, true, 0},
        {"XOM", "NYSE", TickerTier::Warm, 1.8e9, true, 0},
        {"SPY", "NYSE", TickerTier::Hot, 25.0e9, true, 0},
        {"QQQ", "NASDAQ", TickerTier::Hot, 14.0e9, true, 0},
        {"IWM", "NYSE", TickerTier::Warm, 3.5e9, true, 0}
    };
    if (includeTsx) {
        list.push_back({"SHOP.TO", "TSX", TickerTier::Hot, 2.5e8, true, 0});
        list.push_back({"RY.TO", "TSX", TickerTier::Warm, 3.0e8, true, 0});
        list.push_back({"TD.TO", "TSX", TickerTier::Warm, 2.8e8, true, 0});
        list.push_back({"ENB.TO", "TSX", TickerTier::Warm, 2.2e8, true, 0});
        list.push_back({"CNQ.TO", "TSX", TickerTier::Warm, 2.0e8, true, 0});
    }
    return list;
}

}  // namespace quantariat
