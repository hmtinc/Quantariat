#pragma once

#include <functional>
#include <string>

namespace quantariat {

struct LlmResponse {
    bool ok = false;
    std::string provider;
    std::string text;
    std::string error;
};

class ILlmClient {
public:
    virtual ~ILlmClient() = default;
    virtual std::string providerName() const = 0;
    virtual LlmResponse complete(const std::string& systemPrompt,
                                 const std::string& userPrompt) = 0;
};

// Spawns local CLI agents (`agy` for Google Antigravity, `claude` for Claude Code)
// so Quantariat needs no API keys during local development.
class CliLlmClient : public ILlmClient {
public:
    using ExecFn = std::function<std::pair<int, std::string>(const std::string& cmd)>;

    CliLlmClient(std::string provider,
                 std::string binaryPath,
                 ExecFn execFn = nullptr,
                 std::string model = "");

    std::string providerName() const override { return provider_; }
    LlmResponse complete(const std::string& systemPrompt,
                         const std::string& userPrompt) override;

    // Resolves an explicit binary path, PATH lookup, or ~/.local/bin/<name>.
    static std::string resolveBinaryPath(const std::string& configuredPath);
    static bool binaryExists(const std::string& configuredPath);
    static std::pair<int, std::string> defaultExec(const std::string& cmd);

private:
    std::string provider_;
    std::string binaryPath_;
    ExecFn execFn_;
    std::string model_;
};

}  // namespace quantariat
