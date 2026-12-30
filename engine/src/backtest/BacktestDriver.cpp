#include "backtest/BacktestDriver.hpp"

#include "data/YahooSource.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <set>
#include <sstream>
#include <stdexcept>
#include <thread>
#include <unistd.h>

namespace quantariat {
namespace {

std::string shellQuoteSingle(const std::string& s) {
    std::string out = "'";
    for (char c : s) {
        if (c == '\'') out += "'\\''";
        else out += c;
    }
    out += "'";
    return out;
}

std::string fnv1aHash(const std::string& s) {
    uint64_t h = 14695981039346656037ULL;
    for (unsigned char c : s) {
        h ^= c;
        h *= 1099511628211ULL;
    }
    std::ostringstream oss;
    oss << std::hex << h;
    return oss.str();
}

std::vector<std::string> splitCsvLine(const std::string& line) {
    std::vector<std::string> out;
    std::string cur;
    for (char c : line) {
        if (c == ',') {
            out.push_back(std::move(cur));
            cur.clear();
        } else if (c != '\r') {
            cur.push_back(c);
        }
    }
    out.push_back(std::move(cur));
    return out;
}

void indexBarMap(BacktestBarMap& map) {
    std::set<int64_t> uniqueDates;
    map.indexByTickerDate.clear();
    for (auto& [tk, vec] : map.barsByTicker) {
        std::sort(vec.begin(), vec.end(),
                  [](const Candle& a, const Candle& b) { return a.t < b.t; });
        auto& idxMap = map.indexByTickerDate[tk];
        for (size_t i = 0; i < vec.size(); ++i) {
            idxMap[vec[i].t] = i;
            uniqueDates.insert(vec[i].t);
        }
    }
    std::sort(map.benchmarkBars.begin(), map.benchmarkBars.end(),
              [](const Candle& a, const Candle& b) { return a.t < b.t; });
    std::sort(map.fxBars.begin(), map.fxBars.end(),
              [](const Candle& a, const Candle& b) { return a.t < b.t; });
    map.dates.assign(uniqueDates.begin(), uniqueDates.end());
}

}  // namespace

BacktestBarMap BacktestDriver::buildBarMapFromMemory(
    const std::map<std::string, std::vector<Candle>>& barsByTicker,
    const std::vector<Candle>& benchmarkBars,
    const std::vector<Candle>& fxBars,
    double fallbackUsdCad) {
    BacktestBarMap map;
    map.barsByTicker = barsByTicker;
    map.benchmarkBars = benchmarkBars;
    map.fxBars = fxBars;
    map.usedFallbackFx = fxBars.empty();
    (void)fallbackUsdCad;
    indexBarMap(map);
    return map;
}

BacktestBarMap BacktestDriver::loadBars(BarRepo& barRepo,
                                        const BacktestConfig& cfg,
                                        bool backfill,
                                        std::string* statusOut) {
    // Load extra warmup history before fromUnix so rolling 60-bar algos are warm on day 1.
    const int64_t warmupSec = static_cast<int64_t>(cfg.windowBars + 30) * 86400LL * 2LL;
    const int64_t loadFrom = (cfg.fromUnix > warmupSec) ? (cfg.fromUnix - warmupSec) : 0;
    const int64_t loadTo = cfg.toUnix + 86400LL;

    YahooSource yahoo(2.0, 2);
    int fetchedTickers = 0;

    auto ensureTickerBars = [&](const std::string& ticker) -> std::vector<Candle> {
        auto existing = barRepo.getRange(ticker, "1d", loadFrom, loadTo);
        const bool needsFetch = backfill && (existing.empty() ||
                                             existing.front().t > cfg.fromUnix ||
                                             existing.back().t < cfg.toUnix - 7 * 86400LL);
        if (needsFetch) {
            try {
                auto fetched = yahoo.fetchBars(ticker, "1d", loadFrom);
                if (!fetched.empty()) {
                    barRepo.upsertBatch(ticker, "1d", fetched);
                    ++fetchedTickers;
                    existing = barRepo.getRange(ticker, "1d", loadFrom, loadTo);
                }
            } catch (const std::exception&) {
                // Keep whatever local bars exist.
            }
        }
        return existing;
    };

    BacktestBarMap map;
    for (const auto& tk : cfg.tickers) {
        auto bars = ensureTickerBars(tk);
        if (!bars.empty()) {
            map.barsByTicker[tk] = std::move(bars);
        }
    }

    if (!cfg.benchmarkTicker.empty()) {
        map.benchmarkBars = ensureTickerBars(cfg.benchmarkTicker);
    }
    if (!cfg.fxTicker.empty()) {
        map.fxBars = ensureTickerBars(cfg.fxTicker);
    }
    map.usedFallbackFx = map.fxBars.empty();
    indexBarMap(map);

    if (statusOut) {
        std::ostringstream oss;
        oss << "Loaded " << map.barsByTicker.size() << " tickers ("
            << map.dates.size() << " unique dates)";
        if (backfill) oss << ", backfilled=" << fetchedTickers;
        if (map.usedFallbackFx) oss << ", fx=fallback(" << cfg.fallbackUsdCad << ")";
        *statusOut = oss.str();
    }
    return map;
}

void BacktestDriver::writeBarsCsv(const BacktestBarMap& data, const std::string& path) {
    std::ofstream out(path, std::ios::trunc);
    if (!out.is_open()) {
        throw std::runtime_error("Failed to open bars CSV for writing: " + path);
    }
    out << "ticker,t,o,h,l,c,v\n";
    out << std::setprecision(10);
    for (const auto& [tk, vec] : data.barsByTicker) {
        for (const auto& c : vec) {
            out << tk << "," << c.t << ","
                << c.o << "," << c.h << "," << c.l << ","
                << c.c << "," << c.v << "\n";
        }
    }
}

std::vector<AlgoResult> BacktestDriver::parseSignalCsvForAlgo(
    const std::string& algoId,
    const std::string& csvPath,
    SignalTensor& tensor) {
    std::ifstream in(csvPath);
    if (!in.is_open()) {
        throw std::runtime_error("Failed to open signal CSV: " + csvPath);
    }

    std::vector<AlgoResult> parsed;
    std::string line;
    if (!std::getline(in, line)) return parsed;  // skip header

    while (std::getline(in, line)) {
        if (line.empty()) continue;
        auto cols = splitCsvLine(line);
        if (cols.size() < 11) continue;

        int64_t t = std::stoll(cols[0]);
        AlgoResult r;
        r.algoId = algoId;
        r.ticker = cols[1];
        r.score = cols[2].empty() ? 0.0 : std::stod(cols[2]);
        r.confidence = cols[3].empty() ? 0.0 : std::stod(cols[3]);
        r.side = cols[4].empty() ? "hold" : cols[4];
        r.stop = cols[5].empty() ? 0.0 : std::stod(cols[5]);
        r.target = cols[6].empty() ? 0.0 : std::stod(cols[6]);

        auto addDiag = [&](const char* key, const std::string& val) {
            if (!val.empty()) {
                double d = std::stod(val);
                if (std::isfinite(d)) r.diagnostics[key] = d;
            }
        };
        addDiag("gkyz_vol", cols[7]);
        addDiag("ou_half_life", cols[8]);
        addDiag("amihud_shock", cols[9]);
        addDiag("perm_entropy", cols[10]);

        tensor.byDateTicker[t][r.ticker].push_back(r);
        parsed.push_back(std::move(r));
    }
    return parsed;
}

SignalTensor BacktestDriver::runAlgos(const BacktestBarMap& data,
                                      const std::vector<AlgoMeta>& algos,
                                      const BacktestConfig& cfg,
                                      std::string* progressOut) {
    SignalTensor tensor;
    tensor.algos = algos;
    if (data.barsByTicker.empty() || algos.empty()) return tensor;

    const std::filesystem::path driverPath =
        std::filesystem::path(cfg.algosDir) / "_backtest_driver.R";
    if (!std::filesystem::exists(driverPath)) {
        throw std::runtime_error("Missing R backtest driver: " + driverPath.string());
    }

    // Build deterministic cache key.
    std::ostringstream keyStream;
    keyStream << cfg.fromUnix << "|" << cfg.toUnix << "|" << cfg.windowBars << "|";
    for (const auto& [tk, vec] : data.barsByTicker) {
        keyStream << tk << ":" << vec.size() << ":"
                  << (vec.empty() ? 0 : vec.back().t) << ";";
    }
    const std::string dataHash = fnv1aHash(keyStream.str());

    std::filesystem::path workDir = cfg.cacheDir.empty()
                                        ? (std::filesystem::temp_directory_path() /
                                           ("quantariat_bt_" + std::to_string(getpid())))
                                        : std::filesystem::path(cfg.cacheDir);
    std::error_code ec;
    std::filesystem::create_directories(workDir, ec);

    const std::filesystem::path barsCsv = workDir / ("bars_" + dataHash + ".csv");
    writeBarsCsv(data, barsCsv.string());

    std::vector<std::string> outCsvPaths(algos.size());
    std::vector<std::string> errors(algos.size());
    std::atomic<size_t> nextIdx{0};

    const int nThreads = std::max(1, std::min(cfg.maxParallelAlgos, static_cast<int>(algos.size())));
    auto worker = [&]() {
        while (true) {
            size_t i = nextIdx.fetch_add(1);
            if (i >= algos.size()) break;
            const auto& algo = algos[i];
            std::string cacheName = "sig_" + dataHash + "_" + algo.id + ".csv";
            std::filesystem::path outPath = workDir / cacheName;
            outCsvPaths[i] = outPath.string();

            if (cfg.useCache && !cfg.cacheDir.empty() && std::filesystem::exists(outPath)) {
                continue;
            }

            std::string cmd = shellQuoteSingle(cfg.rscriptPath) + " --vanilla " +
                              shellQuoteSingle(driverPath.string()) + " " +
                              shellQuoteSingle(algo.path) + " " +
                              shellQuoteSingle(barsCsv.string()) + " " +
                              shellQuoteSingle(outPath.string()) + " " +
                              std::to_string(cfg.fromUnix) + " " +
                              std::to_string(cfg.toUnix) + " " +
                              std::to_string(cfg.windowBars);

            FILE* pipe = popen(cmd.c_str(), "r");
            if (!pipe) {
                errors[i] = "Failed to spawn Rscript for " + algo.id;
                continue;
            }
            std::array<char, 1024> buf{};
            std::ostringstream stdoutBuf;
            while (fgets(buf.data(), static_cast<int>(buf.size()), pipe) != nullptr) {
                stdoutBuf << buf.data();
            }
            int rc = pclose(pipe);
            if (rc != 0) {
                errors[i] = "R backtest driver failed for " + algo.id +
                            " (rc=" + std::to_string(rc) + "): " + stdoutBuf.str();
            }
        }
    };

    std::vector<std::thread> threads;
    threads.reserve(static_cast<size_t>(nThreads));
    for (int t = 0; t < nThreads; ++t) {
        threads.emplace_back(worker);
    }
    for (auto& th : threads) th.join();

    int okCount = 0;
    for (size_t i = 0; i < algos.size(); ++i) {
        if (!errors[i].empty()) {
            throw std::runtime_error(errors[i]);
        }
        parseSignalCsvForAlgo(algos[i].id, outCsvPaths[i], tensor);
        ++okCount;
    }

    for (const auto& [t, _] : tensor.byDateTicker) {
        tensor.dates.push_back(t);
    }
    std::sort(tensor.dates.begin(), tensor.dates.end());

    if (cfg.cacheDir.empty()) {
        std::filesystem::remove_all(workDir, ec);
    }

    if (progressOut) {
        std::ostringstream oss;
        oss << "Evaluated " << okCount << " R algorithms across "
            << tensor.dates.size() << " trading days";
        *progressOut = oss.str();
    }
    return tensor;
}

}  // namespace quantariat