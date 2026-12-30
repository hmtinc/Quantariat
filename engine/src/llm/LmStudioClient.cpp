#include "llm/LmStudioClient.hpp"

#include "core/Json.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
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

std::string toLower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

bool looksLikeEmbeddingModel(const std::string& id, const std::string& type) {
    if (!type.empty()) {
        std::string t = toLower(type);
        if (t == "embedding" || t == "embeddings") return true;
    }
    std::string low = toLower(id);
    return low.find("embedding") != std::string::npos ||
           low.find("embed-") != std::string::npos ||
           low.find("-embed") != std::string::npos;
}

std::pair<int, std::string> parseCurlWithCode(const std::string& raw, int exitCode) {
    if (exitCode != 0 && raw.find('\n') == std::string::npos) {
        return {0, raw};
    }
    size_t nl = raw.find_last_of('\n');
    if (nl == std::string::npos) {
        return {0, raw};
    }
    std::string body = raw.substr(0, nl);
    std::string codeStr = raw.substr(nl + 1);
    while (!codeStr.empty() && (codeStr.back() == '\r' || codeStr.back() == ' ')) {
        codeStr.pop_back();
    }
    int httpCode = 0;
    try {
        httpCode = std::stoi(codeStr);
    } catch (...) {
        httpCode = 0;
    }
    if (exitCode != 0 && httpCode == 0) {
        return {0, body.empty() ? raw : body};
    }
    return {httpCode, body};
}

struct TempFileGuard {
    std::filesystem::path path;
    ~TempFileGuard() {
        if (!path.empty()) {
            std::error_code ec;
            std::filesystem::remove(path, ec);
        }
    }
};

}  // namespace

LmStudioClient::LmStudioClient(std::string endpoint,
                               std::string model,
                               HttpPostFn httpPost,
                               bool unloadAfterUse,
                               ExecFn execFn)
    : endpoint_(normalizeEndpoint(endpoint)),
      model_(std::move(model)),
      httpPost_(httpPost ? std::move(httpPost) : HttpPostFn(defaultHttpPost)),
      unloadAfterUse_(unloadAfterUse),
      execFn_(std::move(execFn)) {}

std::string LmStudioClient::providerName() const {
    return model_.empty() ? "lmstudio" : ("lmstudio:" + model_);
}

std::string LmStudioClient::normalizeEndpoint(const std::string& raw) {
    std::string s = raw;
    auto first = s.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return "http://127.0.0.1:1234";
    auto last = s.find_last_not_of(" \t\r\n");
    s = s.substr(first, last - first + 1);
    while (!s.empty() && s.back() == '/') {
        s.pop_back();
    }
    if (s.rfind("http://", 0) != 0 && s.rfind("https://", 0) != 0) {
        s = "http://" + s;
    }
    return s;
}

bool LmStudioClient::isLocalEndpoint(const std::string& endpoint) {
    std::string low = toLower(normalizeEndpoint(endpoint));
    return low.rfind("http://127.0.0.1", 0) == 0 ||
           low.rfind("https://127.0.0.1", 0) == 0 ||
           low.rfind("http://localhost", 0) == 0 ||
           low.rfind("https://localhost", 0) == 0 ||
           low.rfind("http://[::1]", 0) == 0 ||
           low.rfind("https://[::1]", 0) == 0;
}

int LmStudioClient::extractPort(const std::string& endpoint) {
    std::string norm = normalizeEndpoint(endpoint);
    size_t schemeEnd = norm.find("://");
    size_t hostStart = (schemeEnd == std::string::npos) ? 0 : schemeEnd + 3;
    size_t pathStart = norm.find('/', hostStart);
    std::string authority = (pathStart == std::string::npos)
                                ? norm.substr(hostStart)
                                : norm.substr(hostStart, pathStart - hostStart);
    size_t colon = authority.rfind(':');
    if (colon != std::string::npos && authority.find(']') < colon) {
        try {
            int p = std::stoi(authority.substr(colon + 1));
            if (p > 0 && p <= 65535) return p;
        } catch (...) {
        }
    } else if (colon != std::string::npos && authority.find('[') == std::string::npos) {
        try {
            int p = std::stoi(authority.substr(colon + 1));
            if (p > 0 && p <= 65535) return p;
        } catch (...) {
        }
    }
    return 1234;
}

std::string LmStudioClient::resolveLmsBinary() {
    std::string fromPath = CliLlmClient::resolveBinaryPath("lms");
    if (!fromPath.empty()) return fromPath;
    if (const char* home = std::getenv("HOME")) {
        auto candidate = std::filesystem::path(home) / ".lmstudio" / "bin" / "lms";
        if (isExecutableFile(candidate)) {
            return candidate.string();
        }
    }
    return "";
}

bool LmStudioClient::unloadModel(const std::string& modelId, ExecFn execFn) {
    if (modelId.empty()) return false;
    std::string lmsBin;
    if (execFn) {
        // Allow injected mock execFn in tests even on machines without lms installed.
        lmsBin = resolveLmsBinary();
        if (lmsBin.empty()) lmsBin = "lms";
    } else {
        lmsBin = resolveLmsBinary();
        if (lmsBin.empty()) return false;
        execFn = CliLlmClient::defaultExec;
    }
    const std::string cmd =
        shellQuoteSingle(lmsBin) + " unload " + shellQuoteSingle(modelId) + " >/dev/null 2>&1";
    auto [rc, _] = execFn(cmd);
    return rc == 0;
}

std::pair<bool, std::string> LmStudioClient::startLocalServer(const std::string& endpoint,
                                                              ExecFn execFn) {
    const std::string norm = normalizeEndpoint(endpoint);
    if (!isLocalEndpoint(norm)) {
        return {false, "Refusing to start LM Studio server for non-local endpoint: " + norm};
    }
    std::string lmsBin;
    if (execFn) {
        lmsBin = resolveLmsBinary();
        if (lmsBin.empty()) lmsBin = "lms";
    } else {
        lmsBin = resolveLmsBinary();
        if (lmsBin.empty()) {
            return {false, "LM Studio CLI ('lms') not found in PATH or ~/.lmstudio/bin/lms"};
        }
        execFn = CliLlmClient::defaultExec;
    }
    const int port = extractPort(norm);
    const std::string cmd =
        shellQuoteSingle(lmsBin) + " server start --port " + std::to_string(port) + " 2>&1";
    auto [rc, out] = execFn(cmd);
    return {rc == 0, out};
}

std::pair<bool, std::string> LmStudioClient::stopLocalServer(ExecFn execFn) {
    std::string lmsBin;
    if (execFn) {
        lmsBin = resolveLmsBinary();
        if (lmsBin.empty()) lmsBin = "lms";
    } else {
        lmsBin = resolveLmsBinary();
        if (lmsBin.empty()) {
            return {false, "LM Studio CLI ('lms') not found"};
        }
        execFn = CliLlmClient::defaultExec;
    }
    // Unload any models currently held in memory first, then stop the server.
    execFn(shellQuoteSingle(lmsBin) + " unload --all >/dev/null 2>&1");
    const std::string cmd = shellQuoteSingle(lmsBin) + " server stop 2>&1";
    auto [rc, out] = execFn(cmd);
    return {rc == 0, out};
}

std::pair<int, std::string> LmStudioClient::defaultHttpGet(const std::string& url) {
    const std::string cmd =
        "curl -sS --connect-timeout 2 --max-time 4 -w '\\n%{http_code}' " +
        shellQuoteSingle(url) + " 2>&1";
    auto [rc, out] = CliLlmClient::defaultExec(cmd);
    return parseCurlWithCode(out, rc);
}

std::pair<int, std::string> LmStudioClient::defaultHttpPost(const std::string& url,
                                                            const std::string& jsonBody) {
    static std::atomic<uint64_t> counter{0};
    TempFileGuard tmp;
    tmp.path = std::filesystem::temp_directory_path() /
               ("quantariat_lms_" + std::to_string(::getpid()) + "_" +
                std::to_string(++counter) + ".json");
    {
        std::ofstream f(tmp.path, std::ios::binary | std::ios::trunc);
        if (!f.is_open()) {
            return {0, "Failed to write temporary request payload"};
        }
        f << jsonBody;
    }

    const std::string cmd =
        "curl -sS --connect-timeout 5 --max-time 240 "
        "-H 'Content-Type: application/json' "
        "-X POST --data-binary @" + shellQuoteSingle(tmp.path.string()) +
        " -w '\\n%{http_code}' " + shellQuoteSingle(url) + " 2>&1";
    auto [rc, out] = CliLlmClient::defaultExec(cmd);
    return parseCurlWithCode(out, rc);
}

LlmResponse LmStudioClient::complete(const std::string& systemPrompt,
                                     const std::string& userPrompt) {
    LlmResponse resp;
    resp.provider = providerName();

    if (model_.empty()) {
        resp.error = "LM Studio model ID is empty";
        return resp;
    }

    JsonValue::Array messages;
    if (!systemPrompt.empty()) {
        JsonValue sys;
        sys["role"] = "system";
        sys["content"] = systemPrompt;
        messages.push_back(std::move(sys));
    }
    {
        JsonValue usr;
        usr["role"] = "user";
        usr["content"] = userPrompt;
        messages.push_back(std::move(usr));
    }

    JsonValue payload;
    payload["model"] = model_;
    payload["messages"] = std::move(messages);
    payload["temperature"] = 0.1;
    payload["max_tokens"] = 2048;
    // Prevent local reasoning models (e.g. Qwen3.5) from spending minutes generating
    // thousands of <think> tokens before emitting the JSON array.
    payload["reasoning_effort"] = "none";

    const std::string url = endpoint_ + "/v1/chat/completions";
    auto [httpCode, body] = httpPost_(url, payload.dump(false));

    // If a server/model rejects reasoning_effort with HTTP 400, retry once without it.
    if (httpCode == 400 && toLower(body).find("reasoning_effort") != std::string::npos) {
        JsonValue fallbackPayload;
        fallbackPayload["model"] = model_;
        fallbackPayload["messages"] = payload.at("messages");
        fallbackPayload["temperature"] = 0.1;
        fallbackPayload["max_tokens"] = 2048;
        std::tie(httpCode, body) = httpPost_(url, fallbackPayload.dump(false));
    }

    // Free unified memory/KV cache immediately on low-memory local machines once
    // the call finishes (including after a timeout so a stalled model isn't left resident).
    if (unloadAfterUse_ && isLocalEndpoint(endpoint_)) {
        const bool connRefused = (httpCode == 0 && toLower(body).find("failed to connect") != std::string::npos);
        if (!connRefused) {
            unloadModel(model_, execFn_);
        }
    }

    if (httpCode == 0) {
        resp.error = "Cannot reach LM Studio server at " + endpoint_ +
                     (body.empty() ? " (is Local Server running?)" : (": " + body));
        return resp;
    }

    if (httpCode < 200 || httpCode >= 300) {
        std::string errMsg = "LM Studio HTTP " + std::to_string(httpCode);
        try {
            JsonValue errJson = JsonValue::parse(body);
            if (errJson.contains("error")) {
                const auto& e = errJson.at("error");
                if (e.isObject() && e.contains("message")) {
                    errMsg += ": " + e.at("message").asString();
                } else if (e.isString()) {
                    errMsg += ": " + e.asString();
                }
            } else if (!body.empty()) {
                errMsg += ": " + body.substr(0, 240);
            }
        } catch (...) {
            if (!body.empty()) errMsg += ": " + body.substr(0, 240);
        }
        resp.error = errMsg;
        return resp;
    }

    try {
        JsonValue root = JsonValue::parse(body);
        if (!root.contains("choices") || !root.at("choices").isArray() ||
            root.at("choices").asArray().empty()) {
            resp.error = "LM Studio returned no choices in completion response";
            return resp;
        }
        const auto& first = root.at("choices").asArray()[0];
        if (!first.contains("message") || !first.at("message").contains("content")) {
            resp.error = "LM Studio response missing choices[0].message.content";
            return resp;
        }
        resp.text = first.at("message").at("content").asString();
        resp.ok = true;
        return resp;
    } catch (const std::exception& ex) {
        resp.error = std::string("Failed to parse LM Studio response JSON: ") + ex.what();
        return resp;
    }
}

LmStudioDiscovery LmStudioClient::discoverModels(const std::string& endpoint,
                                                 HttpGetFn httpGet,
                                                 ExecFn execFn) {
    LmStudioDiscovery disc;
    disc.endpoint = normalizeEndpoint(endpoint);
    if (!httpGet) httpGet = defaultHttpGet;
    if (!execFn) execFn = CliLlmClient::defaultExec;

    std::vector<std::string> order;
    std::map<std::string, LmStudioModelInfo> byId;

    auto upsert = [&](const LmStudioModelInfo& info) {
        if (info.id.empty()) return;
        auto it = byId.find(info.id);
        if (it == byId.end()) {
            order.push_back(info.id);
            byId[info.id] = info;
        } else {
            if (it->second.displayName.empty() && !info.displayName.empty()) {
                it->second.displayName = info.displayName;
            }
            if (!it->second.loaded && info.loaded) {
                it->second.loaded = true;
            }
            if (it->second.quantization.empty() && !info.quantization.empty()) {
                it->second.quantization = info.quantization;
            }
        }
    };

    bool gotHttp = false;
    // 1. Try LM Studio native REST endpoint (/api/v0/models) for rich metadata
    {
        auto [code, body] = httpGet(disc.endpoint + "/api/v0/models");
        if (code == 200) {
            try {
                JsonValue root = JsonValue::parse(body);
                if (root.isObject() && root.contains("data") && root.at("data").isArray()) {
                    disc.serverReachable = true;
                    gotHttp = true;
                    for (const auto& item : root.at("data").asArray()) {
                        if (!item.isObject() || !item.contains("id")) continue;
                        std::string id = item.at("id").asString();
                        std::string type = item.contains("type") ? item.at("type").asString() : "";
                        if (looksLikeEmbeddingModel(id, type)) continue;
                        LmStudioModelInfo m;
                        m.id = id;
                        m.loaded = item.contains("state") && item.at("state").asString() == "loaded";
                        if (item.contains("quantization") && item.at("quantization").isString()) {
                            m.quantization = item.at("quantization").asString();
                        }
                        upsert(m);
                    }
                }
            } catch (...) {
            }
        }
    }

    // 2. Fallback to OpenAI-compatible /v1/models
    if (!gotHttp) {
        auto [code, body] = httpGet(disc.endpoint + "/v1/models");
        if (code == 200) {
            try {
                JsonValue root = JsonValue::parse(body);
                if (root.isObject() && root.contains("data") && root.at("data").isArray()) {
                    disc.serverReachable = true;
                    gotHttp = true;
                    for (const auto& item : root.at("data").asArray()) {
                        if (!item.isObject() || !item.contains("id")) continue;
                        std::string id = item.at("id").asString();
                        if (looksLikeEmbeddingModel(id, "")) continue;
                        LmStudioModelInfo m;
                        m.id = id;
                        m.loaded = true;
                        upsert(m);
                    }
                }
            } catch (...) {
            }
        }
    }

    // 3. Also inspect downloaded models via `lms ls --json` so display names & offline models appear
    bool gotCli = false;
    const std::string lmsBin = resolveLmsBinary();
    if (!lmsBin.empty()) {
        auto [rc, out] = execFn(shellQuoteSingle(lmsBin) + " ls --json 2>/dev/null");
        if (rc == 0 && !out.empty()) {
            try {
                JsonValue root = JsonValue::parse(out);
                if (root.isArray()) {
                    gotCli = true;
                    for (const auto& item : root.asArray()) {
                        if (!item.isObject()) continue;
                        std::string type = item.contains("type") ? item.at("type").asString() : "";
                        std::string id = item.contains("modelKey")
                                             ? item.at("modelKey").asString()
                                             : (item.contains("id") ? item.at("id").asString() : "");
                        if (id.empty() || looksLikeEmbeddingModel(id, type)) continue;
                        LmStudioModelInfo m;
                        m.id = id;
                        if (item.contains("displayName") && item.at("displayName").isString()) {
                            m.displayName = item.at("displayName").asString();
                        }
                        if (item.contains("quantization")) {
                            const auto& q = item.at("quantization");
                            if (q.isObject() && q.contains("name") && q.at("name").isString()) {
                                m.quantization = q.at("name").asString();
                            } else if (q.isString()) {
                                m.quantization = q.asString();
                            }
                        }
                        upsert(m);
                    }
                }
            } catch (...) {
            }
        }
    }

    for (const auto& id : order) {
        auto info = byId[id];
        if (info.displayName.empty()) info.displayName = info.id;
        disc.models.push_back(std::move(info));
    }

    if (gotHttp && gotCli) disc.source = "http+cli";
    else if (gotHttp) disc.source = "http";
    else if (gotCli) disc.source = "cli";
    else disc.source = "none";

    if (!disc.serverReachable) {
        if (!disc.models.empty()) {
            disc.error = "LM Studio server is offline at " + disc.endpoint +
                         " (found " + std::to_string(disc.models.size()) +
                         " downloaded model(s) via lms CLI; start Local Server in LM Studio or run 'lms server start')";
        } else {
            disc.error = "LM Studio server is not reachable at " + disc.endpoint +
                         " and no downloaded models were found via lms CLI.";
        }
    }
    return disc;
}

}  // namespace quantariat
