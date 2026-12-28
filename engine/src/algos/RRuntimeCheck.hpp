#pragma once

#include <string>

namespace quantariat {

struct RCheckResult {
    bool ok = false;
    std::string path;
    std::string version;
    std::string error;
};

class RRuntimeCheck {
public:
    static RCheckResult check(const std::string& rscriptPath = "Rscript");
    static RCheckResult verifyOrDie(const std::string& rscriptPath = "Rscript");
};

}  // namespace quantariat
