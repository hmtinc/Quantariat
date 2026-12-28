#pragma once

#include "algos/AlgoRegistry.hpp"
#include "core/Types.hpp"

#include <string>
#include <vector>

namespace quantariat {

struct AlgoBatchItem {
    std::string ticker;
    std::string horizon;  // "1h" | "1d"
    std::vector<Candle> candles;
};

class AlgoRunner {
public:
    explicit AlgoRunner(std::string rscriptPath = "Rscript");

    std::vector<AlgoResult> runBatch(const AlgoMeta& algo,
                                     const std::vector<AlgoBatchItem>& batch) const;

    static std::string serializeBatchJson(const std::vector<AlgoBatchItem>& batch);
    static std::vector<AlgoResult> parseResultsJson(const std::string& algoId,
                                                    const std::string& jsonOutput);

private:
    std::string rscriptPath_;
};

}  // namespace quantariat
