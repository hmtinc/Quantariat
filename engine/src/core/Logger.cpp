#include "core/Logger.hpp"

#include "core/Clock.hpp"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>

namespace quantariat {

Logger::Logger(const std::string& logsDir, LogLevel minLevel)
    : logsDir_(logsDir), minLevel_(minLevel) {
    if (!logsDir_.empty()) {
        std::error_code ec;
        std::filesystem::create_directories(logsDir_, ec);
        logFilePath_ = (std::filesystem::path(logsDir_) / "quantariat.jsonl").string();
    }
}

LogLevel Logger::parseLevel(const std::string& levelStr) {
    std::string s = levelStr;
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (s == "debug") return LogLevel::Debug;
    if (s == "warn" || s == "warning") return LogLevel::Warn;
    if (s == "error") return LogLevel::Error;
    return LogLevel::Info;
}

std::string Logger::levelToString(LogLevel level) {
    switch (level) {
        case LogLevel::Debug: return "DEBUG";
        case LogLevel::Info:  return "INFO";
        case LogLevel::Warn:  return "WARN";
        case LogLevel::Error: return "ERROR";
    }
    return "INFO";
}

std::string Logger::escapeJson(const std::string& input) {
    std::ostringstream oss;
    for (unsigned char c : input) {
        switch (c) {
            case '"':  oss << "\\\""; break;
            case '\\': oss << "\\\\"; break;
            case '\b': oss << "\\b";  break;
            case '\f': oss << "\\f";  break;
            case '\n': oss << "\\n";  break;
            case '\r': oss << "\\r";  break;
            case '\t': oss << "\\t";  break;
            default:
                if (c < 0x20) {
                    oss << "\\u" << std::hex << std::setw(4) << std::setfill('0')
                        << static_cast<int>(c) << std::dec;
                } else {
                    oss << static_cast<char>(c);
                }
        }
    }
    return oss.str();
}

void Logger::debug(const std::string& component, const std::string& message) {
    log(LogLevel::Debug, component, message);
}

void Logger::info(const std::string& component, const std::string& message) {
    log(LogLevel::Info, component, message);
}

void Logger::warn(const std::string& component, const std::string& message) {
    log(LogLevel::Warn, component, message);
}

void Logger::error(const std::string& component, const std::string& message) {
    log(LogLevel::Error, component, message);
}

void Logger::log(LogLevel level, const std::string& component, const std::string& message) {
    if (static_cast<int>(level) < static_cast<int>(minLevel_)) {
        return;
    }

    const std::string ts = formatUtcIso8601(nowUnixSeconds());
    const std::string line =
        "{\"ts\":\"" + ts +
        "\",\"level\":\"" + levelToString(level) +
        "\",\"component\":\"" + escapeJson(component) +
        "\",\"msg\":\"" + escapeJson(message) + "\"}\n";

    if (!logFilePath_.empty()) {
        std::ofstream out(logFilePath_, std::ios::app);
        if (out.is_open()) {
            out << line;
        }
    }

    if (level == LogLevel::Error || level == LogLevel::Warn) {
        std::cerr << "[" << levelToString(level) << "] " << component << ": " << message << "\n";
    }
}

}  // namespace quantariat
