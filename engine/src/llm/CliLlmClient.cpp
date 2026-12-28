#include "llm/CliLlmClient.hpp"

#include <array>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <sstream>
#include <unistd.h>

namespace quantariat {
namespace {

std::string shellQuoteSingle(const std::string& s) {
    std::string out = "'";
    for (char c : s) {
        if (c == '\'') out += "'\\''";
        else out += c;
    }
    out += "'";
    return out;
}

bool isExecutableFile(const std::filesystem::path& p) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(p, ec)) return false;
    return ::access(p.c_str(), X_OK) == 0;
}

}  // namespace

CliLlmClient::CliLlmClient(std::string provider,
                           std::string binaryPath,
                           ExecFn execFn,
                           std::string model)
    : provider_(std::move(provider)),
      binaryPath_(std::move(binaryPath)),
      execFn_(execFn ? std::move(execFn) : ExecFn(defaultExec)),
      model_(std::move(model)) {}

std::string CliLlmClient::resolveBinaryPath(const std::string& configuredPath) {
    if (configuredPath.empty()) return "";

    std::filesystem::path p(configuredPath);
    if (p.is_absolute() || configuredPath.find('/') != std::string::npos) {
        return isExecutableFile(p) ? p.string() : "";
    }

    // Check PATH
    if (const char* pathEnv = std::getenv("PATH")) {
        std::stringstream ss(pathEnv);
        std::string dir;
        while (std::getline(ss, dir, ':')) {
            if (dir.empty()) continue;
            auto candidate = std::filesystem::path(dir) / configuredPath;
            if (isExecutableFile(candidate)) {
                return candidate.string();
            }
        }
    }

    // Check common user-local install location (~/.local/bin/<name>)
    if (const char* home = std::getenv("HOME")) {
        auto localBin = std::filesystem::path(home) / ".local/bin" / configuredPath;
        if (isExecutableFile(localBin)) {
            return localBin.string();
        }
    }

    return "";
}

bool CliLlmClient::binaryExists(const std::string& configuredPath) {
    return !resolveBinaryPath(configuredPath).empty();
}

std::pair<int, std::string> CliLlmClient::defaultExec(const std::string& cmd) {
    FILE* pipe = popen(cmd.c_str(), "r");
    if (!pipe) {
        return {-1, "Failed to spawn CLI LLM process"};
    }
    std::array<char, 4096> buf{};
    std::ostringstream oss;
    while (fgets(buf.data(), static_cast<int>(buf.size()), pipe) != nullptr) {
        oss << buf.data();
    }
    int rc = pclose(pipe);
    return {rc, oss.str()};
}

LlmResponse CliLlmClient::complete(const std::string& systemPrompt,
                                   const std::string& userPrompt) {
    LlmResponse resp;
    resp.provider = provider_;

    std::string resolved = resolveBinaryPath(binaryPath_);
    if (resolved.empty()) {
        // When an injected execFn is used in tests, still allow non-existent mock paths.
        if (!binaryPath_.empty() && binaryPath_.rfind("mock://", 0) == 0) {
            resolved = binaryPath_;
        } else {
            resp.error = "CLI binary not found or not executable: " + binaryPath_;
            return resp;
        }
    }

    std::string combinedPrompt;
    if (!systemPrompt.empty()) {
        combinedPrompt = systemPrompt + "\n\n" + userPrompt;
    } else {
        combinedPrompt = userPrompt;
    }

    // Both `agy [--model <id>] -p "<prompt>"` and `claude -p "<prompt>"` use -p for non-interactive print mode.
    std::string cmd = shellQuoteSingle(resolved);
    if (!model_.empty()) {
        cmd += " --model " + shellQuoteSingle(model_);
    }
    cmd += " -p " + shellQuoteSingle(combinedPrompt) + " 2>&1";

    auto [rc, output] = execFn_(cmd);
    if (rc != 0) {
        resp.error = "CLI provider '" + provider_ + "' exited with code " +
                     std::to_string(rc) + (output.empty() ? "" : ": " + output);
        return resp;
    }

    resp.ok = true;
    resp.text = std::move(output);
    return resp;
}

}  // namespace quantariat
