#include "core/SecretsStore.hpp"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <sys/stat.h>

#if defined(__APPLE__)
#include <CoreFoundation/CoreFoundation.h>
#include <Security/Security.h>
#endif

namespace quantariat {
namespace {

std::string trimLine(const std::string& s) {
    size_t start = s.find_first_not_of(" \t\r\n");
    if (start == std::string::npos) return "";
    size_t end = s.find_last_not_of(" \t\r\n");
    return s.substr(start, end - start + 1);
}

std::map<std::string, std::string> parseEnvFile(const std::string& path) {
    std::map<std::string, std::string> entries;
    std::ifstream in(path);
    if (!in.is_open()) {
        return entries;
    }
    std::string line;
    while (std::getline(in, line)) {
        line = trimLine(line);
        if (line.empty() || line[0] == '#') continue;
        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        entries[trimLine(line.substr(0, eq))] = trimLine(line.substr(eq + 1));
    }
    return entries;
}

}  // namespace

SecretsStore::SecretsStore(const std::string& serviceName)
    : serviceName_(serviceName) {}

std::string SecretsStore::fallbackFilePath() {
    const char* home = std::getenv("HOME");
    std::string base = home ? std::string(home) : ".";
    return base + "/.config/quantariat/secrets.env";
}

std::string SecretsStore::backendName() const {
#if defined(__APPLE__)
    return "macOS Keychain (fallback: ~/.config/quantariat/secrets.env)";
#else
    return "file (~/.config/quantariat/secrets.env, chmod 600)";
#endif
}

std::optional<std::string> SecretsStore::readFromFile(const std::string& key) const {
    auto entries = parseEnvFile(fallbackFilePath());
    auto it = entries.find(key);
    if (it == entries.end() || it->second.empty()) {
        return std::nullopt;
    }
    return it->second;
}

bool SecretsStore::writeToFile(const std::string& key, const std::string& value) const {
    const std::string path = fallbackFilePath();
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(path).parent_path(), ec);
    if (ec) return false;

    auto entries = parseEnvFile(path);
    entries[key] = value;

    std::ofstream out(path, std::ios::trunc);
    if (!out.is_open()) return false;
    for (const auto& [k, v] : entries) {
        out << k << "=" << v << "\n";
    }
    out.close();

    chmod(path.c_str(), S_IRUSR | S_IWUSR);
    return true;
}

bool SecretsStore::setSecret(const std::string& key, const std::string& value) const {
#if defined(__APPLE__)
    CFStringRef service = CFStringCreateWithCString(
        kCFAllocatorDefault, serviceName_.c_str(), kCFStringEncodingUTF8);
    CFStringRef account = CFStringCreateWithCString(
        kCFAllocatorDefault, key.c_str(), kCFStringEncodingUTF8);
    CFDataRef data = CFDataCreate(
        kCFAllocatorDefault,
        reinterpret_cast<const UInt8*>(value.data()),
        static_cast<CFIndex>(value.size()));

    CFMutableDictionaryRef query = CFDictionaryCreateMutable(
        kCFAllocatorDefault, 0,
        &kCFTypeDictionaryKeyCallBacks,
        &kCFTypeDictionaryValueCallBacks);
    CFDictionarySetValue(query, kSecClass, kSecClassGenericPassword);
    CFDictionarySetValue(query, kSecAttrService, service);
    CFDictionarySetValue(query, kSecAttrAccount, account);

    CFMutableDictionaryRef addDict = CFDictionaryCreateMutableCopy(kCFAllocatorDefault, 0, query);
    CFDictionarySetValue(addDict, kSecValueData, data);

    OSStatus status = SecItemAdd(addDict, nullptr);
    if (status == errSecDuplicateItem) {
        CFMutableDictionaryRef updateAttrs = CFDictionaryCreateMutable(
            kCFAllocatorDefault, 0,
            &kCFTypeDictionaryKeyCallBacks,
            &kCFTypeDictionaryValueCallBacks);
        CFDictionarySetValue(updateAttrs, kSecValueData, data);
        status = SecItemUpdate(query, updateAttrs);
        CFRelease(updateAttrs);
    }

    CFRelease(addDict);
    CFRelease(query);
    CFRelease(data);
    CFRelease(account);
    CFRelease(service);

    if (status == errSecSuccess) {
        return true;
    }
    return writeToFile(key, value);
#else
    return writeToFile(key, value);
#endif
}

std::optional<std::string> SecretsStore::getSecret(const std::string& key) const {
    if (const char* envVal = std::getenv(key.c_str()); envVal && envVal[0] != '\0') {
        return std::string(envVal);
    }

#if defined(__APPLE__)
    CFStringRef service = CFStringCreateWithCString(
        kCFAllocatorDefault, serviceName_.c_str(), kCFStringEncodingUTF8);
    CFStringRef account = CFStringCreateWithCString(
        kCFAllocatorDefault, key.c_str(), kCFStringEncodingUTF8);

    CFMutableDictionaryRef query = CFDictionaryCreateMutable(
        kCFAllocatorDefault, 0,
        &kCFTypeDictionaryKeyCallBacks,
        &kCFTypeDictionaryValueCallBacks);
    CFDictionarySetValue(query, kSecClass, kSecClassGenericPassword);
    CFDictionarySetValue(query, kSecAttrService, service);
    CFDictionarySetValue(query, kSecAttrAccount, account);
    CFDictionarySetValue(query, kSecReturnData, kCFBooleanTrue);
    CFDictionarySetValue(query, kSecMatchLimit, kSecMatchLimitOne);

    CFTypeRef resultRef = nullptr;
    OSStatus status = SecItemCopyMatching(query, &resultRef);

    CFRelease(query);
    CFRelease(account);
    CFRelease(service);

    if (status == errSecSuccess && resultRef != nullptr) {
        CFDataRef data = static_cast<CFDataRef>(resultRef);
        std::string result(
            reinterpret_cast<const char*>(CFDataGetBytePtr(data)),
            static_cast<size_t>(CFDataGetLength(data)));
        CFRelease(resultRef);
        return result;
    }
#endif

    return readFromFile(key);
}

bool SecretsStore::hasSecret(const std::string& key) const {
    return getSecret(key).has_value();
}

}  // namespace quantariat
