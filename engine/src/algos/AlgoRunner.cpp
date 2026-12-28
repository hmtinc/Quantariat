#include "algos/AlgoRunner.hpp"

#include "core/Json.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>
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

}  // namespace

AlgoRunner::AlgoRunner(std::string rscriptPath)
    : rscriptPath_(rscriptPath.empty() ? "Rscript" : std::move(rscriptPath)) {}

std::string AlgoRunner::serializeBatchJson(const std::vector<AlgoBatchItem>& batch) {
    JsonValue::Array arr;
    arr.reserve(batch.size());
    for (const auto& item : batch) {
        JsonValue::Array ts, os, hs, ls, cs, vs;
        ts.reserve(item.candles.size());
        os.reserve(item.candles.size());
        hs.reserve(item.candles.size());
        ls.reserve(item.candles.size());
        cs.reserve(item.candles.size());
        vs.reserve(item.candles.size());
        for (const auto& c : item.candles) {
            ts.emplace_back(c.t);
            os.emplace_back(c.o);
            hs.emplace_back(c.h);
            ls.emplace_back(c.l);
            cs.emplace_back(c.c);
            vs.emplace_back(c.v);
        }
        JsonValue candlesObj;
        candlesObj["t"] = std::move(ts);
        candlesObj["o"] = std::move(os);
        candlesObj["h"] = std::move(hs);
        candlesObj["l"] = std::move(ls);
        candlesObj["c"] = std::move(cs);
        candlesObj["v"] = std::move(vs);

        JsonValue rec;
        rec["ticker"] = item.ticker;
        rec["horizon"] = item.horizon;
        rec["candles"] = std::move(candlesObj);
        arr.push_back(std::move(rec));
    }
    return JsonValue(std::move(arr)).dump(false);
}

std::vector<AlgoResult> AlgoRunner::parseResultsJson(const std::string& algoId,
                                                     const std::string& jsonOutput) {
    std::vector<AlgoResult> results;
    JsonValue root = JsonValue::parse(jsonOutput);
    if (!root.isArray()) {
        throw std::runtime_error("Algo " + algoId + " did not return a JSON array");
    }

    for (const auto& item : root.asArray()) {
        AlgoResult r;
        r.algoId = algoId;
        r.ticker = item.at("ticker").asString();
        r.score = std::clamp(item.at("score").asDouble(0.0), -100.0, 100.0);
        r.confidence = std::clamp(item.at("confidence").asDouble(0.0), 0.0, 1.0);
        r.side = item.at("side").asString();
        if (r.side.empty()) r.side = "hold";
        r.stop = item.at("stop").asDouble(0.0);
        r.target = item.at("target").asDouble(0.0);
        r.note = item.at("note").asString();

        const auto& diag = item.at("diagnostics");
        if (diag.isObject()) {
            for (const auto& [k, v] : diag.asObject()) {
                if (v.isNumber()) {
                    r.diagnostics[k] = v.asDouble();
                }
            }
        }
        results.push_back(std::move(r));
    }
    return results;
}

std::vector<AlgoResult> AlgoRunner::runBatch(const AlgoMeta& algo,
                                             const std::vector<AlgoBatchItem>& batch) const {
    if (batch.empty()) return {};

    // Write JSON batch to a temp file and pass via stdin redirection so we never deadlock on pipe buffer.
    auto tmpPath = std::filesystem::temp_directory_path() /
                   ("quantariat_batch_" + std::to_string(getpid()) + "_" + algo.id + ".json");
    {
        std::ofstream out(tmpPath, std::ios::trunc);
        if (!out.is_open()) {
            throw std::runtime_error("Failed to create temp batch file: " + tmpPath.string());
        }
        out << serializeBatchJson(batch);
    }

    std::string cmd = shellQuoteSingle(rscriptPath_) + " --vanilla " +
                      shellQuoteSingle(algo.path) + " < " +
                      shellQuoteSingle(tmpPath.string());

    FILE* pipe = popen(cmd.c_str(), "r");
    if (!pipe) {
        std::error_code ec;
        std::filesystem::remove(tmpPath, ec);
        throw std::runtime_error("Failed to spawn Rscript for " + algo.id);
    }

    std::array<char, 4096> buf{};
    std::ostringstream stdoutBuf;
    while (fgets(buf.data(), static_cast<int>(buf.size()), pipe) != nullptr) {
        stdoutBuf << buf.data();
    }
    int rc = pclose(pipe);

    std::error_code ec;
    std::filesystem::remove(tmpPath, ec);

    if (rc != 0) {
        throw std::runtime_error("R script " + algo.id + " exited with non-zero code " +
                                 std::to_string(rc));
    }

    return parseResultsJson(algo.id, stdoutBuf.str());
}

}  // namespace quantariat
