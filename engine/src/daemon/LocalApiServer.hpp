#pragma once

#include "core/Config.hpp"
#include "core/Logger.hpp"
#include "core/SecretsStore.hpp"
#include "storage/SqliteDatabase.hpp"

#include <atomic>
#include <functional>
#include <string>

namespace quantariat {

struct ApiResponse {
    int statusCode = 200;
    std::string jsonBody;
};

class LocalApiServer {
public:
    using RunJobFn = std::function<bool(const std::string& jobId)>;
    using KillJobFn = std::function<bool(int pid)>;
    using JobLogFn = std::function<std::string(int pid)>;

    LocalApiServer(Config& cfg,
                   SqliteDatabase& db,
                   SecretsStore& secrets,
                   Logger& logger,
                   std::atomic<bool>& paused,
                   RunJobFn runJob = nullptr,
                   KillJobFn killJob = nullptr,
                   JobLogFn jobLog = nullptr);

    // Pure request router — directly unit-testable without sockets.
    ApiResponse handleRequest(const std::string& method,
                              const std::string& path,
                              const std::string& body);

    // Blocking accept loop on a Unix domain socket until stopFlag becomes true.
    void serveUnixSocket(const std::string& socketPath, std::atomic<bool>& stopFlag);

    static std::string defaultSocketPath(const Config& cfg);

private:
    Config& cfg_;
    SqliteDatabase& db_;
    SecretsStore& secrets_;
    Logger& logger_;
    std::atomic<bool>& paused_;
    RunJobFn runJob_;
    KillJobFn killJob_;
    JobLogFn jobLog_;
};

}  // namespace quantariat
