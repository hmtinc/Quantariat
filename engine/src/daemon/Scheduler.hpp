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
    std::string dailyEt;  // optional "HH:MM" Eastern Time for once-daily jobs (e.g. "16:30")
};

class Scheduler {
public:
    void registerJob(JobSpec spec);
    void setEnabled(const std::string& jobId, bool enabled);
    void updateJob(const std::string& jobId, int intervalSec, bool enabled, const std::string& dailyEt = "");
    std::vector<JobSpec> dueJobs(int64_t nowUnix) const;
    void markRun(const std::string& jobId, int64_t nowUnix);
    int64_t nextRun(const std::string& jobId) const;
    const std::vector<JobSpec>& jobs() const { return jobs_; }

    static bool isWithinActiveWindow(int64_t nowUnix,
                                     const std::string& startEt,
                                     const std::string& endEt,
                                     bool weekdaysOnly = true);

private:
    std::vector<JobSpec> jobs_;
};

}  // namespace quantariat
