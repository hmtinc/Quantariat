#pragma once

#include "llm/CliLlmClient.hpp"

#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace quantariat {

struct LmStudioModelInfo {
    std::string id;
    std::string displayName;
    bool loaded = false;
    std::string quantization;
};

struct LmStudioDiscovery {
    bool serverReachable = false;
    std::string endpoint;
    std::string source;  // "http" | "cli" | "http+cli" | "none"
    std::vector<LmStudioModelInfo> models;
    std::string error;
};

// Local LM Studio client speaking LM Studio's OpenAI-compatible HTTP API
// (default http://127.0.0.1:1234/v1/chat/completions) with model discovery
// via /api/v0/models, /v1/models, and `~/.lmstudio/bin/lms ls --json`.
class LmStudioClient : public ILlmClient {
public:
    // (httpCode, responseBodyOrError)
    using HttpGetFn = std::function<std::pair<int, std::string>(const std::string& url)>;
    using HttpPostFn = std::function<std::pair<int, std::string>(const std::string& url,
                                                                 const std::string& jsonBody)>;
    using ExecFn = std::function<std::pair<int, std::string>(const std::string& cmd)>;

    LmStudioClient(std::string endpoint,
                   std::string model,
                   HttpPostFn httpPost = nullptr,
                   bool unloadAfterUse = true,
                   ExecFn execFn = nullptr);

    std::string providerName() const override;
    LlmResponse complete(const std::string& systemPrompt,
                         const std::string& userPrompt) override;

    static std::string normalizeEndpoint(const std::string& raw);
    static bool isLocalEndpoint(const std::string& endpoint);
    static int extractPort(const std::string& endpoint);
    static std::string resolveLmsBinary();
    static bool unloadModel(const std::string& modelId, ExecFn execFn = nullptr);
    static std::pair<bool, std::string> startLocalServer(const std::string& endpoint,
                                                         ExecFn execFn = nullptr);
    static std::pair<bool, std::string> stopLocalServer(ExecFn execFn = nullptr);
    static LmStudioDiscovery discoverModels(const std::string& endpoint,
                                            HttpGetFn httpGet = nullptr,
                                            ExecFn execFn = nullptr);

    static std::pair<int, std::string> defaultHttpGet(const std::string& url);
    static std::pair<int, std::string> defaultHttpPost(const std::string& url,
                                                       const std::string& jsonBody);

private:
    std::string endpoint_;
    std::string model_;
    HttpPostFn httpPost_;
    bool unloadAfterUse_ = true;
    ExecFn execFn_;
};

}  // namespace quantariat
