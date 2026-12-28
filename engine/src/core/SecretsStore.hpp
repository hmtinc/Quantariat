#pragma once

#include <optional>
#include <string>

namespace quantariat {

// Thin wrapper over macOS Keychain (with chmod 600 file fallback at
// ~/.config/quantariat/secrets.env for Linux / headless dev).
// Secret values are NEVER written to logs, configs, or published JSON.
class SecretsStore {
public:
    explicit SecretsStore(const std::string& serviceName = "com.quantariat.engine");

    bool setSecret(const std::string& key, const std::string& value) const;
    std::optional<std::string> getSecret(const std::string& key) const;
    bool hasSecret(const std::string& key) const;
    std::string backendName() const;

    static std::string fallbackFilePath();

private:
    std::string serviceName_;

    std::optional<std::string> readFromFile(const std::string& key) const;
    bool writeToFile(const std::string& key, const std::string& value) const;
};

}  // namespace quantariat
