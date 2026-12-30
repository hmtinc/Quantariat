#include "core/Config.hpp"

#include "core/Json.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>

namespace quantariat {
namespace {

std::string trim(const std::string& s) {
    size_t start = 0;
    while (start < s.size() && std::isspace(static_cast<unsigned char>(s[start]))) {
        ++start;
    }
    size_t end = s.size();
    while (end > start && std::isspace(static_cast<unsigned char>(s[end - 1]))) {
        --end;
    }
    return s.substr(start, end - start);
}

std::string stripComment(const std::string& line) {
    bool inQuotes = false;
    for (size_t i = 0; i < line.size(); ++i) {
        if (line[i] == '"' && (i == 0 || line[i - 1] != '\\')) {
            inQuotes = !inQuotes;
        } else if (line[i] == '#' && !inQuotes) {
            return line.substr(0, i);
        }
    }
    return line;
}

std::string unquote(const std::string& value) {
    if (value.size() >= 2 && value.front() == '"' && value.back() == '"') {
        return value.substr(1, value.size() - 2);
    }
    return value;
}

bool parseBool(const std::string& value) {
    std::string lower = value;
    std::transform(lower.begin(), lower.end(), lower.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return lower == "true" || lower == "1";
}

std::vector<std::string> parseStringArray(const std::string& value) {
    std::vector<std::string> out;
    if (value.size() < 2 || value.front() != '[' || value.back() != ']') {
        return out;
    }
    std::string inner = value.substr(1, value.size() - 2);
    std::stringstream ss(inner);
    std::string item;
    while (std::getline(ss, item, ',')) {
        item = unquote(trim(item));
        if (!item.empty()) {
            out.push_back(item);
        }
    }
    return out;
}

void applyKeyValue(Config& cfg,
                   const std::string& section,
                   const std::string& key,
                   const std::string& rawValue) {
    std::string val = trim(rawValue);
    if (section == "general") {
        if (key == "data_dir") cfg.dataDir = unquote(val);
        else if (key == "algos_dir") cfg.algosDir = unquote(val);
        else if (key == "rscript_path") cfg.rscriptPath = unquote(val);
        else if (key == "log_level") cfg.logLevel = unquote(val);
    } else if (section == "universe") {
        if (key == "min_price") cfg.minPrice = std::stod(val);
        else if (key == "min_avg_dollar_vol") cfg.minAvgDollarVol = std::stod(val);
        else if (key == "include_tsx") cfg.includeTsx = parseBool(val);
        else if (key == "tsx_max_symbols") cfg.tsxMaxSymbols = std::stoi(val);
        else if (key == "tier1_max") cfg.tier1Max = std::stoi(val);
        else if (key == "tier2_max") cfg.tier2Max = std::stoi(val);
    } else if (section == "schedule") {
        if (key == "active_window_enabled") cfg.activeWindowEnabled = parseBool(val);
        else if (key == "active_window_start_et") cfg.activeWindowStartEt = unquote(val);
        else if (key == "active_window_end_et") cfg.activeWindowEndEt = unquote(val);
        else if (key == "active_window_weekdays_only") cfg.activeWindowWeekdaysOnly = parseBool(val);
        else if (key == "tier1_enabled") cfg.tier1Enabled = parseBool(val);
        else if (key == "tier1_interval_sec") cfg.tier1IntervalSec = std::stoi(val);
        else if (key == "tier2_enabled") cfg.tier2Enabled = parseBool(val);
        else if (key == "tier2_interval_sec") cfg.tier2IntervalSec = std::stoi(val);
        else if (key == "tier3_am_enabled") cfg.tier3AmEnabled = parseBool(val);
        else if (key == "tier3_am_et") cfg.tier3AmEt = unquote(val);
        else if (key == "tier3_mid_enabled") cfg.tier3MidEnabled = parseBool(val);
        else if (key == "tier3_mid_et") cfg.tier3MidEt = unquote(val);
        else if (key == "tier3_enabled") cfg.tier3Enabled = parseBool(val);
        else if (key == "tier3_daily_et") cfg.tier3DailyEt = unquote(val);
        else if (key == "news_schedule_enabled") cfg.newsScheduleEnabled = parseBool(val);
        else if (key == "news_interval_sec") cfg.newsIntervalSec = std::stoi(val);
        else if (key == "llm_schedule_enabled") cfg.llmScheduleEnabled = parseBool(val);
        else if (key == "llm_interval_sec") cfg.llmIntervalSec = std::stoi(val);
        else if (key == "publish_interval_sec") cfg.publishIntervalSec = std::stoi(val);
        else if (key == "broker_sync_daily_et") cfg.brokerSyncDailyEt = unquote(val);
    } else if (section == "risk") {
        if (key == "starting_cash") cfg.startingCash = std::stod(val);
        else if (key == "max_pct_per_stock") cfg.maxPctPerStock = std::stod(val);
        else if (key == "min_order_dollars") cfg.minOrderDollars = std::stod(val);
        else if (key == "min_hold_hours") cfg.minHoldHours = std::stoi(val);
        else if (key == "max_hold_hours") cfg.maxHoldHours = std::stoi(val);
        else if (key == "paper_slippage_bps") cfg.paperSlippageBps = std::stod(val);
        else if (key == "small_cap_slippage_bps") cfg.smallCapSlippageBps = std::stod(val);
        else if (key == "consensus_min_pct") cfg.consensusMinPct = std::stod(val);
        else if (key == "min_gkyz_vol") cfg.minGkyzVol = std::stod(val);
        else if (key == "max_open_positions") cfg.maxOpenPositions = std::stoi(val);
        else if (key == "max_new_buys_per_day") cfg.maxNewBuysPerDay = std::stoi(val);
        else if (key == "buy_enter_threshold") cfg.buyEnterThreshold = std::stod(val);
        else if (key == "block_closed_market_trades") cfg.blockClosedMarketTrades = parseBool(val);
    } else if (section == "llm") {
        if (key == "mode") cfg.llmMode = unquote(val);
        else if (key == "enabled_providers") cfg.enabledProviders = parseStringArray(val);
        else if (key == "primary_provider") cfg.primaryProvider = unquote(val);
        else if (key == "trader_model") cfg.traderModel = unquote(val);
        else if (key == "reduced_llm_off_hours") cfg.reducedLlmOffHours = parseBool(val);
        else if (key == "agy_enabled") cfg.agyEnabled = parseBool(val);
        else if (key == "agy_path") cfg.agyPath = unquote(val);
        else if (key == "agy_models") cfg.agyModels = parseStringArray(val);
        else if (key == "claude_enabled") cfg.claudeEnabled = parseBool(val);
        else if (key == "claude_path") cfg.claudePath = unquote(val);
        else if (key == "claude_models") cfg.claudeModels = parseStringArray(val);
        else if (key == "lmstudio_enabled") cfg.lmstudioEnabled = parseBool(val);
        else if (key == "lmstudio_endpoint") cfg.lmstudioEndpoint = unquote(val);
        else if (key == "lmstudio_models") cfg.lmstudioModels = parseStringArray(val);
    } else if (section == "broker") {
        if (key == "active_mode") cfg.activeBrokerMode = unquote(val);
    } else if (section == "publish") {
        if (key == "enabled") cfg.publishEnabled = parseBool(val);
        else if (key == "git_repo_path") cfg.gitRepoPath = unquote(val);
        else if (key == "subfolder") cfg.publishSubfolder = unquote(val);
    } else if (section == "news") {
        if (key == "yahoo_news_enabled") cfg.yahooNewsEnabled = parseBool(val);
        else if (key == "rss_enabled") cfg.rssEnabled = parseBool(val);
        else if (key == "rss_feeds") {
            cfg.rssFeeds.clear();
            for (const auto& u : parseStringArray(val)) {
                cfg.rssFeeds.push_back({u, ""});
            }
        }
        else if (key == "include_general_macro") cfg.includeGeneralMacro = parseBool(val);
        else if (key == "lookback_hours") cfg.newsLookbackHours = std::stoi(val);
        else if (key == "max_headlines_per_ticker") cfg.maxHeadlinesPerTicker = std::stoi(val);
        else if (key == "max_market_headlines") cfg.maxMarketHeadlines = std::stoi(val);
        else if (key == "news_char_budget") cfg.newsCharBudget = std::stoi(val);
    } else if (section == "options") {
        if (key == "enabled") cfg.optionsEnabled = parseBool(val);
        else if (key == "provider") cfg.optionsProvider = unquote(val);
        else if (key == "interval_sec") cfg.optionsIntervalSec = std::stoi(val);
        else if (key == "max_tickers_per_run") cfg.optionsMaxTickers = std::stoi(val);
        else if (key == "only_during_market_hours") cfg.optionsOnlyMarketHours = parseBool(val);
    }
}

}  // namespace

std::string Config::defaultDataDir() {
    const char* home = std::getenv("HOME");
    std::string base = home ? std::string(home) : ".";
#if defined(__APPLE__)
    return base + "/Library/Application Support/Quantariat";
#else
    return base + "/.local/share/quantariat";
#endif
}

std::string Config::resolvedDataDir() const {
    return dataDir.empty() ? defaultDataDir() : dataDir;
}

std::string Config::databasePath() const {
    return (std::filesystem::path(resolvedDataDir()) / "quantariat.db").string();
}

std::string Config::logsDir() const {
    return (std::filesystem::path(resolvedDataDir()) / "logs").string();
}

Config Config::loadFromFile(const std::string& path) {
    std::ifstream in(path);
    if (!in.is_open()) {
        throw std::runtime_error("Failed to open config file: " + path);
    }

    Config cfg;
    cfg.loadedFrom = std::filesystem::absolute(path).string();
    std::string section;
    std::string line;
    size_t lineNo = 0;

    while (std::getline(in, line)) {
        ++lineNo;
        std::string cleaned = trim(stripComment(line));
        if (cleaned.empty()) {
            continue;
        }
        if (cleaned.front() == '[' && cleaned.back() == ']') {
            section = trim(cleaned.substr(1, cleaned.size() - 2));
            continue;
        }
        size_t eq = cleaned.find('=');
        if (eq == std::string::npos) {
            throw std::runtime_error("Malformed TOML line " + std::to_string(lineNo) +
                                     " in " + path + ": " + cleaned);
        }
        std::string key = trim(cleaned.substr(0, eq));
        std::string val = trim(cleaned.substr(eq + 1));
        applyKeyValue(cfg, section, key, val);
    }

    // Resolve relative algos_dir against config parent dir (e.g. code/configs/default.toml -> code/algos)
    std::filesystem::path algosPath(cfg.algosDir);
    if (algosPath.is_relative() && !std::filesystem::exists(algosPath)) {
        auto configDir = std::filesystem::path(cfg.loadedFrom).parent_path();
        auto candidate = configDir.parent_path() / algosPath;
        if (std::filesystem::exists(candidate)) {
            cfg.algosDir = std::filesystem::weakly_canonical(candidate).string();
        }
    }

    // Load persisted UI JSON overrides from data_dir (if present) so restarts never reset settings.
    const std::filesystem::path dataDirPath(cfg.resolvedDataDir());
    auto loadOverride = [&](const std::string& filename, auto&& applyFn) {
        auto p = dataDirPath / filename;
        if (!std::filesystem::exists(p)) return;
        std::ifstream f(p);
        if (!f.is_open()) return;
        std::ostringstream oss;
        oss << f.rdbuf();
        try {
            JsonValue j = JsonValue::parse(oss.str());
            if (j.isObject()) applyFn(j);
        } catch (...) {
        }
    };

    loadOverride("llm_config.json", [&](const JsonValue& j) {
        if (j.contains("agy_enabled")) cfg.agyEnabled = j.at("agy_enabled").asBool(cfg.agyEnabled);
        if (j.contains("agy_path")) cfg.agyPath = j.at("agy_path").asString();
        if (j.contains("agy_models") && j.at("agy_models").isArray()) {
            cfg.agyModels.clear();
            for (const auto& m : j.at("agy_models").asArray()) {
                if (m.isString() && !m.asString().empty()) {
                    cfg.agyModels.push_back(m.asString());
                }
            }
        }
        if (j.contains("claude_enabled")) cfg.claudeEnabled = j.at("claude_enabled").asBool(cfg.claudeEnabled);
        if (j.contains("claude_path")) cfg.claudePath = j.at("claude_path").asString();
        if (j.contains("claude_models") && j.at("claude_models").isArray()) {
            cfg.claudeModels.clear();
            for (const auto& m : j.at("claude_models").asArray()) {
                if (m.isString() && !m.asString().empty()) {
                    cfg.claudeModels.push_back(m.asString());
                }
            }
        }
        if (j.contains("lmstudio_enabled")) cfg.lmstudioEnabled = j.at("lmstudio_enabled").asBool(cfg.lmstudioEnabled);
        if (j.contains("lmstudio_endpoint") && j.at("lmstudio_endpoint").isString()) {
            cfg.lmstudioEndpoint = j.at("lmstudio_endpoint").asString();
        }
        if (j.contains("lmstudio_models") && j.at("lmstudio_models").isArray()) {
            cfg.lmstudioModels.clear();
            for (const auto& m : j.at("lmstudio_models").asArray()) {
                if (m.isString() && !m.asString().empty()) {
                    cfg.lmstudioModels.push_back(m.asString());
                }
            }
        }
        if (j.contains("llm_mode")) cfg.llmMode = j.at("llm_mode").asString();
        if (j.contains("primary_provider")) cfg.primaryProvider = j.at("primary_provider").asString();
        if (j.contains("trader_model")) cfg.traderModel = j.at("trader_model").asString();
        if (j.contains("reduced_llm_off_hours")) {
            cfg.reducedLlmOffHours = j.at("reduced_llm_off_hours").asBool(cfg.reducedLlmOffHours);
        }
        cfg.enabledProviders.clear();
        if (cfg.agyEnabled) cfg.enabledProviders.push_back("agy");
        if (cfg.claudeEnabled) cfg.enabledProviders.push_back("claude");
        if (cfg.lmstudioEnabled) cfg.enabledProviders.push_back("lmstudio");
    });

    loadOverride("risk_config.json", [&](const JsonValue& j) {
        if (j.contains("max_pct_per_stock")) cfg.maxPctPerStock = j.at("max_pct_per_stock").asDouble(cfg.maxPctPerStock);
        if (j.contains("min_order_dollars")) cfg.minOrderDollars = j.at("min_order_dollars").asDouble(cfg.minOrderDollars);
        if (j.contains("min_hold_hours")) cfg.minHoldHours = j.at("min_hold_hours").asInt(cfg.minHoldHours);
        if (j.contains("max_hold_hours")) cfg.maxHoldHours = j.at("max_hold_hours").asInt(cfg.maxHoldHours);
        if (j.contains("paper_slippage_bps")) cfg.paperSlippageBps = j.at("paper_slippage_bps").asDouble(cfg.paperSlippageBps);
        if (j.contains("include_tsx")) cfg.includeTsx = j.at("include_tsx").asBool(cfg.includeTsx);
        if (j.contains("min_gkyz_vol")) cfg.minGkyzVol = j.at("min_gkyz_vol").asDouble(cfg.minGkyzVol);
        if (j.contains("max_open_positions")) cfg.maxOpenPositions = j.at("max_open_positions").asInt(cfg.maxOpenPositions);
        if (j.contains("max_new_buys_per_day")) cfg.maxNewBuysPerDay = j.at("max_new_buys_per_day").asInt(cfg.maxNewBuysPerDay);
        if (j.contains("buy_enter_threshold")) cfg.buyEnterThreshold = j.at("buy_enter_threshold").asDouble(cfg.buyEnterThreshold);
        if (j.contains("block_closed_market_trades")) {
            cfg.blockClosedMarketTrades = j.at("block_closed_market_trades").asBool(cfg.blockClosedMarketTrades);
        }
    });

    loadOverride("publish_config.json", [&](const JsonValue& j) {
        if (j.contains("publish_enabled")) cfg.publishEnabled = j.at("publish_enabled").asBool(cfg.publishEnabled);
        if (j.contains("git_repo_path")) cfg.gitRepoPath = j.at("git_repo_path").asString();
        if (j.contains("publish_subfolder")) cfg.publishSubfolder = j.at("publish_subfolder").asString();
    });

    loadOverride("news_config.json", [&](const JsonValue& j) {
        if (j.contains("yahoo_news_enabled")) cfg.yahooNewsEnabled = j.at("yahoo_news_enabled").asBool(cfg.yahooNewsEnabled);
        if (j.contains("rss_enabled")) cfg.rssEnabled = j.at("rss_enabled").asBool(cfg.rssEnabled);
        if (j.contains("rss_feeds") && j.at("rss_feeds").isArray()) {
            cfg.rssFeeds.clear();
            for (const auto& u : j.at("rss_feeds").asArray()) {
                if (u.isString() && !u.asString().empty()) {
                    cfg.rssFeeds.push_back({u.asString(), ""});
                } else if (u.isObject() && u.contains("url") && !u.at("url").asString().empty()) {
                    std::string tag = u.contains("tag") ? u.at("tag").asString() : "";
                    cfg.rssFeeds.push_back({u.at("url").asString(), tag});
                }
            }
        }
        if (j.contains("include_general_macro")) cfg.includeGeneralMacro = j.at("include_general_macro").asBool(cfg.includeGeneralMacro);
        if (j.contains("lookback_hours")) cfg.newsLookbackHours = j.at("lookback_hours").asInt(cfg.newsLookbackHours);
        if (j.contains("max_headlines_per_ticker")) cfg.maxHeadlinesPerTicker = j.at("max_headlines_per_ticker").asInt(cfg.maxHeadlinesPerTicker);
        if (j.contains("max_market_headlines")) cfg.maxMarketHeadlines = j.at("max_market_headlines").asInt(cfg.maxMarketHeadlines);
        if (j.contains("news_char_budget")) cfg.newsCharBudget = j.at("news_char_budget").asInt(cfg.newsCharBudget);
    });

    loadOverride("options_config.json", [&](const JsonValue& j) {
        if (j.contains("enabled")) cfg.optionsEnabled = j.at("enabled").asBool(cfg.optionsEnabled);
        if (j.contains("provider")) cfg.optionsProvider = j.at("provider").asString();
        if (j.contains("interval_sec")) cfg.optionsIntervalSec = j.at("interval_sec").asInt(cfg.optionsIntervalSec);
        if (j.contains("max_tickers_per_run")) cfg.optionsMaxTickers = j.at("max_tickers_per_run").asInt(cfg.optionsMaxTickers);
        if (j.contains("only_during_market_hours")) cfg.optionsOnlyMarketHours = j.at("only_during_market_hours").asBool(cfg.optionsOnlyMarketHours);
    });

    loadOverride("schedule_config.json", [&](const JsonValue& j) {
        if (j.contains("active_window_enabled")) cfg.activeWindowEnabled = j.at("active_window_enabled").asBool(cfg.activeWindowEnabled);
        if (j.contains("active_window_start_et")) cfg.activeWindowStartEt = j.at("active_window_start_et").asString();
        if (j.contains("active_window_end_et")) cfg.activeWindowEndEt = j.at("active_window_end_et").asString();
        if (j.contains("active_window_weekdays_only")) cfg.activeWindowWeekdaysOnly = j.at("active_window_weekdays_only").asBool(cfg.activeWindowWeekdaysOnly);
        if (j.contains("tier1_enabled")) cfg.tier1Enabled = j.at("tier1_enabled").asBool(cfg.tier1Enabled);
        if (j.contains("tier1_interval_sec")) cfg.tier1IntervalSec = j.at("tier1_interval_sec").asInt(cfg.tier1IntervalSec);
        if (j.contains("tier2_enabled")) cfg.tier2Enabled = j.at("tier2_enabled").asBool(cfg.tier2Enabled);
        if (j.contains("tier2_interval_sec")) cfg.tier2IntervalSec = j.at("tier2_interval_sec").asInt(cfg.tier2IntervalSec);
        if (j.contains("tier3_am_enabled")) cfg.tier3AmEnabled = j.at("tier3_am_enabled").asBool(cfg.tier3AmEnabled);
        if (j.contains("tier3_am_et")) cfg.tier3AmEt = j.at("tier3_am_et").asString();
        if (j.contains("tier3_mid_enabled")) cfg.tier3MidEnabled = j.at("tier3_mid_enabled").asBool(cfg.tier3MidEnabled);
        if (j.contains("tier3_mid_et")) cfg.tier3MidEt = j.at("tier3_mid_et").asString();
        if (j.contains("tier3_enabled")) cfg.tier3Enabled = j.at("tier3_enabled").asBool(cfg.tier3Enabled);
        if (j.contains("tier3_daily_et")) cfg.tier3DailyEt = j.at("tier3_daily_et").asString();
        if (j.contains("news_schedule_enabled")) cfg.newsScheduleEnabled = j.at("news_schedule_enabled").asBool(cfg.newsScheduleEnabled);
        if (j.contains("news_interval_sec")) cfg.newsIntervalSec = j.at("news_interval_sec").asInt(cfg.newsIntervalSec);
        if (j.contains("options_enabled")) cfg.optionsEnabled = j.at("options_enabled").asBool(cfg.optionsEnabled);
        if (j.contains("options_interval_sec")) cfg.optionsIntervalSec = j.at("options_interval_sec").asInt(cfg.optionsIntervalSec);
        if (j.contains("llm_schedule_enabled")) cfg.llmScheduleEnabled = j.at("llm_schedule_enabled").asBool(cfg.llmScheduleEnabled);
        if (j.contains("llm_interval_sec")) cfg.llmIntervalSec = j.at("llm_interval_sec").asInt(cfg.llmIntervalSec);
        if (j.contains("publish_enabled")) cfg.publishEnabled = j.at("publish_enabled").asBool(cfg.publishEnabled);
        if (j.contains("publish_interval_sec")) cfg.publishIntervalSec = j.at("publish_interval_sec").asInt(cfg.publishIntervalSec);
    });

    return cfg;
}

Config Config::loadDefault(const std::string& explicitPath) {
    if (!explicitPath.empty()) {
        return loadFromFile(explicitPath);
    }

    const std::vector<std::string> candidates = {
        "configs/default.toml",
        "../configs/default.toml",
        "../../configs/default.toml",
        "../../../configs/default.toml"
    };
    for (const auto& candidate : candidates) {
        if (std::filesystem::exists(candidate)) {
            return loadFromFile(candidate);
        }
    }

    Config fallback;
    fallback.loadedFrom = "<built-in defaults>";
    return fallback;
}

}  // namespace quantariat
