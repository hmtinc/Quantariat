#include "daemon/Scheduler.hpp"

#include "core/MarketHours.hpp"

#include <algorithm>
#include <cstdlib>

namespace quantariat {
namespace {

bool parseDailyEtMinutes(const std::string& hhmm, int& outMins) {
    size_t colon = hhmm.find(':');
    if (colon == std::string::npos || colon == 0 || colon + 1 >= hhmm.size()) return false;
    try {
        int h = std::stoi(hhmm.substr(0, colon));
        int m = std::stoi(hhmm.substr(colon + 1));
        if (h < 0 || h > 23 || m < 0 || m > 59) return false;
        outMins = h * 60 + m;
        return true;
    } catch (...) {
        return false;
    }
}

bool isEarlierEtDay(const EasternTime& a, const EasternTime& b) {
    if (a.year != b.year) return a.year < b.year;
    if (a.month != b.month) return a.month < b.month;
    return a.day < b.day;
}

}  // namespace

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

void Scheduler::updateJob(const std::string& jobId,
                          int intervalSec,
                          bool enabled,
                          const std::string& dailyEt) {
    for (auto& j : jobs_) {
        if (j.id == jobId) {
            if (intervalSec > 0) j.intervalSec = intervalSec;
            j.enabled = enabled;
            if (!dailyEt.empty()) j.dailyEt = dailyEt;
            return;
        }
    }
}

std::vector<JobSpec> Scheduler::dueJobs(int64_t nowUnix) const {
    std::vector<JobSpec> out;
    for (const auto& j : jobs_) {
        if (!j.enabled) continue;
        int targetMins = 0;
        if (!j.dailyEt.empty() && parseDailyEtMinutes(j.dailyEt, targetMins)) {
            EasternTime nowEt = MarketHours::toEasternTime(nowUnix);
            int nowMins = nowEt.hour * 60 + nowEt.minute;
            if (nowMins < targetMins) continue;
            if (j.lastRunAt == 0) {
                out.push_back(j);
            } else {
                EasternTime lastEt = MarketHours::toEasternTime(j.lastRunAt);
                if (isEarlierEtDay(lastEt, nowEt)) {
                    out.push_back(j);
                }
            }
            continue;
        }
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

bool Scheduler::isWithinActiveWindow(int64_t nowUnix,
                                     const std::string& startEt,
                                     const std::string& endEt,
                                     bool weekdaysOnly) {
    int startMins = 5 * 60;
    int endMins = 19 * 60;
    (void)parseDailyEtMinutes(startEt, startMins);
    (void)parseDailyEtMinutes(endEt, endMins);

    EasternTime et = MarketHours::toEasternTime(nowUnix);
    if (weekdaysOnly && (et.weekday == 0 || et.weekday == 6)) {
        return false;
    }
    int nowMins = et.hour * 60 + et.minute;
    if (startMins <= endMins) {
        return nowMins >= startMins && nowMins < endMins;
    }
    // Overnight wrap support (e.g. 20:00 -> 04:00)
    return nowMins >= startMins || nowMins < endMins;
}

}  // namespace quantariat
