#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace quantariat {

struct ActiveProcess {
    int pid = 0;
    std::string jobId;
    std::string subcommand;
    int64_t startedAt = 0;
};

struct FinishedProcess {
    int pid = 0;
    std::string jobId;
    int exitCode = 0;
    bool killed = false;
};

class ProcessRunner {
public:
    explicit ProcessRunner(std::string selfBinaryPath);

    int spawnSelf(const std::string& jobId,
                  const std::string& subcommand,
                  const std::vector<std::string>& args,
                  const std::string& logFilePath = "");

    std::vector<ActiveProcess> listActive() const;
    std::vector<FinishedProcess> reapFinished();
    bool killProcess(int pid);

private:
    std::string selfBinaryPath_;
    std::map<int, ActiveProcess> active_;
};

}  // namespace quantariat
