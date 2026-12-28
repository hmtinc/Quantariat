#pragma once

#include <string>

namespace quantariat {

enum class LogLevel {
    Debug,
    Info,
    Warn,
    Error
};

class Logger {
public:
    Logger(const std::string& logsDir, LogLevel minLevel = LogLevel::Info);

    void debug(const std::string& component, const std::string& message);
    void info(const std::string& component, const std::string& message);
    void warn(const std::string& component, const std::string& message);
    void error(const std::string& component, const std::string& message);

    void log(LogLevel level, const std::string& component, const std::string& message);
    const std::string& logFilePath() const { return logFilePath_; }

    static LogLevel parseLevel(const std::string& levelStr);

private:
    std::string logsDir_;
    std::string logFilePath_;
    LogLevel minLevel_;

    static std::string levelToString(LogLevel level);
    static std::string escapeJson(const std::string& input);
};

}  // namespace quantariat
