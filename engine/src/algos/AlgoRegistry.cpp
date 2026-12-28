#include "algos/AlgoRegistry.hpp"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>

namespace quantariat {
namespace {

std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

bool parseBool(const std::string& s, bool fallback) {
    std::string low = s;
    std::transform(low.begin(), low.end(), low.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (low == "true" || low == "1" || low == "yes") return true;
    if (low == "false" || low == "0" || low == "no") return false;
    return fallback;
}

}  // namespace

AlgoMeta AlgoRegistry::parseMetadata(const std::string& filePath) {
    namespace fs = std::filesystem;
    fs::path p(filePath);
    AlgoMeta meta;
    meta.id = p.filename().string();
    meta.name = p.stem().string();
    meta.path = fs::absolute(p).string();
    meta.horizon = "1d";
    meta.weight = 1.0;
    meta.enabled = true;

    std::ifstream in(filePath);
    if (!in.is_open()) return meta;

    std::string line;
    int lineCount = 0;
    while (std::getline(in, line) && lineCount < 30) {
        ++lineCount;
        std::string t = trim(line);
        if (t.empty() || t[0] != '#') continue;
        size_t atPos = t.find('@');
        if (atPos == std::string::npos) continue;

        std::string tag = trim(t.substr(atPos + 1));
        size_t sp = tag.find_first_of(" \t:");
        if (sp == std::string::npos) continue;
        std::string key = trim(tag.substr(0, sp));
        std::string val = trim(tag.substr(sp + 1));
        if (!val.empty() && val.front() == ':') val = trim(val.substr(1));

        if (key == "name" && !val.empty()) meta.name = val;
        else if (key == "horizon" && !val.empty()) meta.horizon = val;
        else if (key == "weight") {
            try { meta.weight = std::stod(val); } catch (...) {}
        } else if (key == "enabled") {
            meta.enabled = parseBool(val, true);
        }
    }
    return meta;
}

std::vector<AlgoMeta> AlgoRegistry::scanFolder(const std::string& algosDir) {
    namespace fs = std::filesystem;
    std::vector<AlgoMeta> out;
    if (!fs::exists(algosDir) || !fs::is_directory(algosDir)) {
        return out;
    }

    for (const auto& entry : fs::directory_iterator(algosDir)) {
        if (!entry.is_regular_file()) continue;
        std::string fname = entry.path().filename().string();
        if (fname.empty() || fname[0] == '_') continue;
        if (entry.path().extension() != ".R") continue;
        out.push_back(parseMetadata(entry.path().string()));
    }

    std::sort(out.begin(), out.end(),
              [](const AlgoMeta& a, const AlgoMeta& b) { return a.id < b.id; });
    return out;
}

bool AlgoRegistry::updateMetadata(const std::string& filePath, bool enabled, double weight) {
    std::ifstream in(filePath);
    if (!in.is_open()) return false;

    std::vector<std::string> lines;
    std::string line;
    bool updatedEnabled = false;
    bool updatedWeight = false;

    std::ostringstream weightOss;
    weightOss << std::fixed << std::setprecision(2) << weight;
    const std::string enabledLine = std::string("# @enabled: ") + (enabled ? "true" : "false");
    const std::string weightLine = "# @weight: " + weightOss.str();

    while (std::getline(in, line)) {
        std::string t = trim(line);
        if (t.rfind("# @enabled", 0) == 0) {
            lines.push_back(enabledLine);
            updatedEnabled = true;
        } else if (t.rfind("# @weight", 0) == 0) {
            lines.push_back(weightLine);
            updatedWeight = true;
        } else {
            lines.push_back(line);
        }
    }
    in.close();

    if (!updatedWeight) {
        lines.insert(lines.begin(), weightLine);
    }
    if (!updatedEnabled) {
        lines.insert(lines.begin(), enabledLine);
    }

    std::ofstream out(filePath, std::ios::trunc);
    if (!out.is_open()) return false;
    for (const auto& l : lines) {
        out << l << "\n";
    }
    return true;
}

}  // namespace quantariat
