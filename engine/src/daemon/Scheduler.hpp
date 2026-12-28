#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace quantariat {

struct JobSpec {
    std::string id;
    std::string subcommand;
    std::vector<std::string> args;
    int intervalSec = 300;
    bool enabled = true;
    int64_t lastRunAt = 0;
};

class Scheduler {
public:
    void registerJob(JobSpec spec);
    void setEnabled(const std::string& jobId, bool enabled);
    std::vector<JobSpec> dueJobs(int64_t nowUnix) const;
    void markRun(const std::string& jobId, int64_t nowUnix);
    int64_t nextRun(const std::string& jobId) const;
    const std::vector<JobSpec>& jobs() const { return jobs_; }

private:
    std::vector<JobSpec> jobs_;
};

}  // namespace quantariat
