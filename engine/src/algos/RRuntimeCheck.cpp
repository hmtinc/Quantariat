#include "algos/RRuntimeCheck.hpp"

#include <array>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <sstream>

namespace quantariat {
namespace {

std::string trimWhitespace(const std::string& s) {
    size_t start = s.find_first_not_of(" \t\r\n");
    if (start == std::string::npos) return "";
    size_t end = s.find_last_not_of(" \t\r\n");
    return s.substr(start, end - start + 1);
}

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

RCheckResult RRuntimeCheck::check(const std::string& rscriptPath) {
    RCheckResult result;
    result.path = rscriptPath.empty() ? "Rscript" : rscriptPath;

    // Rscript --version writes to stderr on R 4.x, so redirect 2>&1.
    const std::string cmd = shellQuoteSingle(result.path) + " --version 2>&1";
    FILE* pipe = popen(cmd.c_str(), "r");
    if (!pipe) {
        result.error = "Failed to spawn process for " + result.path;
        return result;
    }

    std::array<char, 256> buffer{};
    std::ostringstream output;
    while (fgets(buffer.data(), static_cast<int>(buffer.size()), pipe) != nullptr) {
        output << buffer.data();
    }

    int rc = pclose(pipe);
    std::string raw = trimWhitespace(output.str());

    if (rc != 0) {
        result.error = "Rscript not found or failed to execute (" + result.path + ")";
        if (!raw.empty()) {
            result.error += ": " + raw;
        }
        return result;
    }

    result.ok = true;
    result.version = raw.empty() ? "unknown" : raw;
    return result;
}

RCheckResult RRuntimeCheck::verifyOrDie(const std::string& rscriptPath) {
    RCheckResult result = check(rscriptPath);
    if (!result.ok) {
        std::cerr << "[FATAL] " << result.error << "\n"
                  << "Quantariat requires Rscript to be installed and available on PATH "
                  << "(or configured via [general].rscript_path).\n"
                  << "On macOS, install R from https://cran.r-project.org/bin/macosx/ "
                  << "or via Homebrew: brew install --cask r\n";
        std::exit(1);
    }
    return result;
}

}  // namespace quantariat
