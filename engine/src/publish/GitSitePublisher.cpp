#include "publish/GitSitePublisher.hpp"

#include "publish/SnapshotBuilder.hpp"

#include <array>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>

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

GitSitePublisher::GitSitePublisher(ExecFn execFn)
    : execFn_(execFn ? std::move(execFn) : ExecFn(defaultExec)) {}

std::pair<int, std::string> GitSitePublisher::defaultExec(const std::string& cmd) {
    FILE* pipe = popen(cmd.c_str(), "r");
    if (!pipe) return {-1, "Failed to spawn git command"};
    std::array<char, 4096> buf{};
    std::ostringstream oss;
    while (fgets(buf.data(), static_cast<int>(buf.size()), pipe) != nullptr) {
        oss << buf.data();
    }
    int rc = pclose(pipe);
    return {rc, oss.str()};
}

PublishResult GitSitePublisher::publishSnapshot(SqliteDatabase& db,
                                                const Config& cfg,
                                                bool dryRun) const {
    PublishResult res;
    if (cfg.gitRepoPath.empty()) {
        res.message = "publish.git_repo_path is not configured";
        return res;
    }

    namespace fs = std::filesystem;
    fs::path targetDir = fs::path(cfg.gitRepoPath) / cfg.publishSubfolder;
    fs::path dataDir = targetDir / "data";
    res.targetDir = dataDir.string();

    auto files = SnapshotBuilder::buildAllowlistedJson(db, cfg);
    for (const auto& [name, content] : files) {
        if (SnapshotBuilder::containsForbiddenSecretKey(content)) {
            res.message = "Blocked publish: forbidden secret keyword detected in " + name;
            return res;
        }
    }

    std::error_code ec;
    fs::create_directories(dataDir, ec);
    if (ec) {
        res.message = "Failed to create publish directory: " + ec.message();
        return res;
    }

    for (const auto& [name, content] : files) {
        std::ofstream out(dataDir / name, std::ios::trunc);
        if (!out.is_open()) {
            res.message = "Failed to write " + name;
            return res;
        }
        out << content << "\n";
        ++res.filesWritten;
    }

    // Auto-copy dashboard index.html if it doesn't exist yet in the target subfolder.
    fs::path destIndex = targetDir / "index.html";
    if (!fs::exists(destIndex)) {
        std::vector<fs::path> candidates = {
            fs::path("web/index.html"),
            fs::path("../web/index.html"),
            fs::path("../../web/index.html")
        };
        if (!cfg.loadedFrom.empty() && cfg.loadedFrom[0] != '<') {
            candidates.insert(candidates.begin(),
                              fs::path(cfg.loadedFrom).parent_path().parent_path() / "web" / "index.html");
        }
        for (const auto& src : candidates) {
            if (fs::exists(src)) {
                fs::copy_file(src, destIndex, fs::copy_options::skip_existing, ec);
                break;
            }
        }
    }

    if (dryRun) {
        res.ok = true;
        res.pushed = false;
        res.message = "Dry run wrote " + std::to_string(res.filesWritten) + " files to " + res.targetDir;
        return res;
    }

    const std::string repoQuoted = shellQuoteSingle(cfg.gitRepoPath);
    const std::string relPath = shellQuoteSingle(cfg.publishSubfolder);
    auto [addRc, addOut] = execFn_("git -C " + repoQuoted + " add " + relPath + " 2>&1");
    if (addRc != 0) {
        res.message = "git add failed: " + addOut;
        return res;
    }

    auto [diffRc, diffOut] = execFn_("git -C " + repoQuoted + " diff --cached --quiet 2>&1");
    if (diffRc == 0) {
        res.ok = true;
        res.pushed = false;
        res.message = "No changes to publish";
        return res;
    }

    auto [commitRc, commitOut] = execFn_(
        "git -C " + repoQuoted + " commit -m 'Quantariat snapshot' 2>&1");
    if (commitRc != 0) {
        res.message = "git commit failed: " + commitOut;
        return res;
    }

    auto [pushRc, pushOut] = execFn_("git -C " + repoQuoted + " push 2>&1");
    if (pushRc != 0) {
        res.message = "git push failed: " + pushOut;
        return res;
    }

    res.ok = true;
    res.pushed = true;
    res.message = "Committed and pushed " + std::to_string(res.filesWritten) + " files";
    return res;
}

}  // namespace quantariat
