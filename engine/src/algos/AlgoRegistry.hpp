#pragma once

#include <string>
#include <vector>

namespace quantariat {

struct AlgoMeta {
    std::string id;        // filename, e.g. "month_dip.R"
    std::string name;      // display name from @name header
    std::string path;      // full path to script
    std::string horizon;   // "1h" | "1d" | "both"
    double weight = 1.0;
    bool enabled = true;
};

class AlgoRegistry {
public:
    static std::vector<AlgoMeta> scanFolder(const std::string& algosDir);
    static AlgoMeta parseMetadata(const std::string& filePath);
    static bool updateMetadata(const std::string& filePath, bool enabled, double weight);
};

}  // namespace quantariat
