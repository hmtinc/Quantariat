#include "daemon/ProcessRunner.hpp"

#include "core/Clock.hpp"

#include <csignal>
#include <fcntl.h>
#include <filesystem>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;

namespace quantariat {

ProcessRunner::ProcessRunner(std::string selfBinaryPath)
    : selfBinaryPath_(std::move(selfBinaryPath)) {}

int ProcessRunner::spawnSelf(const std::string& jobId,
                             const std::string& subcommand,
                             const std::vector<std::string>& args,
                             const std::string& logFilePath) {
    std::vector<std::string> argvStorage;
    argvStorage.push_back(selfBinaryPath_);
    argvStorage.push_back(subcommand);
    for (const auto& a : args) {
        argvStorage.push_back(a);
    }

    std::vector<char*> argv;
    argv.reserve(argvStorage.size() + 1);
    for (auto& s : argvStorage) {
        argv.push_back(s.data());
    }
    argv.push_back(nullptr);

    posix_spawn_file_actions_t fileActions;
    posix_spawn_file_actions_init(&fileActions);
    bool hasRedirect = false;
    if (!logFilePath.empty()) {
        std::error_code ec;
        auto parent = std::filesystem::path(logFilePath).parent_path();
        if (!parent.empty()) std::filesystem::create_directories(parent, ec);
        posix_spawn_file_actions_addopen(&fileActions, STDOUT_FILENO, logFilePath.c_str(),
                                         O_WRONLY | O_CREAT | O_APPEND, 0644);
        posix_spawn_file_actions_adddup2(&fileActions, STDOUT_FILENO, STDERR_FILENO);
        hasRedirect = true;
    }

    pid_t pid = 0;
    int rc = posix_spawn(&pid, selfBinaryPath_.c_str(),
                         hasRedirect ? &fileActions : nullptr,
                         nullptr, argv.data(), environ);
    posix_spawn_file_actions_destroy(&fileActions);
    if (rc != 0) {
        return -1;
    }

    ActiveProcess ap;
    ap.pid = static_cast<int>(pid);
    ap.jobId = jobId;
    ap.subcommand = subcommand;
    ap.startedAt = nowUnixSeconds();
    active_[ap.pid] = std::move(ap);
    return static_cast<int>(pid);
}

std::vector<ActiveProcess> ProcessRunner::listActive() const {
    std::vector<ActiveProcess> out;
    out.reserve(active_.size());
    for (const auto& [_, proc] : active_) {
        out.push_back(proc);
    }
    return out;
}

std::vector<FinishedProcess> ProcessRunner::reapFinished() {
    std::vector<FinishedProcess> finished;
    for (auto it = active_.begin(); it != active_.end(); ) {
        int status = 0;
        pid_t res = waitpid(static_cast<pid_t>(it->first), &status, WNOHANG);
        if (res > 0) {
            FinishedProcess fp;
            fp.pid = it->first;
            fp.jobId = it->second.jobId;
            if (WIFEXITED(status)) {
                fp.exitCode = WEXITSTATUS(status);
            } else if (WIFSIGNALED(status)) {
                fp.exitCode = -WTERMSIG(status);
                fp.killed = true;
            }
            finished.push_back(std::move(fp));
            it = active_.erase(it);
        } else if (res < 0) {
            FinishedProcess fp;
            fp.pid = it->first;
            fp.jobId = it->second.jobId;
            fp.exitCode = -1;
            finished.push_back(std::move(fp));
            it = active_.erase(it);
        } else {
            ++it;
        }
    }
    return finished;
}

bool ProcessRunner::killProcess(int pid) {
    auto it = active_.find(pid);
    if (it == active_.end()) return false;
    return ::kill(static_cast<pid_t>(pid), SIGTERM) == 0;
}

}  // namespace quantariat
