#pragma once

#include "core/Config.hpp"
#include "storage/SqliteDatabase.hpp"

#include <functional>
#include <string>

namespace quantariat {

struct PublishResult {
    bool ok = false;
    bool pushed = false;
    int filesWritten = 0;
    std::string targetDir;
    std::string message;
};

// Host-agnostic static site publisher: writes allowlisted JSON into <repoPath>/<subfolder>/data/,
// commits only if changed, and pushes via git.
class GitSitePublisher {
public:
    using ExecFn = std::function<std::pair<int, std::string>(const std::string& cmd)>;

    explicit GitSitePublisher(ExecFn execFn = nullptr);

    PublishResult publishSnapshot(SqliteDatabase& db,
                                  const Config& cfg,
                                  bool dryRun = false) const;

    static std::pair<int, std::string> defaultExec(const std::string& cmd);

private:
    ExecFn execFn_;
};

}  // namespace quantariat
