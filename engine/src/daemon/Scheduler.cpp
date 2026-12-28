#include "daemon/Scheduler.hpp"

#include <algorithm>

namespace quantariat {

void Scheduler::registerJob(JobSpec spec) {
    auto it = std::find_if(jobs_.begin(), jobs_.end(),
                           [&](const JobSpec& j) { return j.id == spec.id; });
    if (it != jobs_.end()) {
        *it = std::move(spec);
    } else {
        jobs_.push_back(std::move(spec));
    }
}

void Scheduler::setEnabled(const std::string& jobId, bool enabled) {
    for (auto& j : jobs_) {
        if (j.id == jobId) {
            j.enabled = enabled;
            return;
        }
    }
}

std::vector<JobSpec> Scheduler::dueJobs(int64_t nowUnix) const {
    std::vector<JobSpec> out;
    for (const auto& j : jobs_) {
        if (!j.enabled) continue;
        if (j.intervalSec <= 0) continue;
        if (j.lastRunAt == 0 || (nowUnix - j.lastRunAt) >= j.intervalSec) {
            out.push_back(j);
        }
    }
    return out;
}

void Scheduler::markRun(const std::string& jobId, int64_t nowUnix) {
    for (auto& j : jobs_) {
        if (j.id == jobId) {
            j.lastRunAt = nowUnix;
            return;
        }
    }
}

int64_t Scheduler::nextRun(const std::string& jobId) const {
    for (const auto& j : jobs_) {
        if (j.id == jobId) {
            return j.lastRunAt == 0 ? 0 : j.lastRunAt + j.intervalSec;
        }
    }
    return 0;
}

}  // namespace quantariat
