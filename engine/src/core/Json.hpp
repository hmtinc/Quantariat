#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <variant>
#include <vector>

namespace quantariat {

class JsonValue {
public:
    using Array = std::vector<JsonValue>;
    using Object = std::map<std::string, JsonValue>;
    using Storage = std::variant<std::nullptr_t, bool, double, std::string, Array, Object>;

    JsonValue() : data_(nullptr) {}
    JsonValue(std::nullptr_t) : data_(nullptr) {}
    JsonValue(bool b) : data_(b) {}
    JsonValue(int v) : data_(static_cast<double>(v)) {}
    JsonValue(int64_t v) : data_(static_cast<double>(v)) {}
    JsonValue(double d) : data_(d) {}
    JsonValue(const char* s) : data_(std::string(s)) {}
    JsonValue(std::string s) : data_(std::move(s)) {}
    JsonValue(Array a) : data_(std::move(a)) {}
    JsonValue(Object o) : data_(std::move(o)) {}

    bool isNull() const { return std::holds_alternative<std::nullptr_t>(data_); }
    bool isBool() const { return std::holds_alternative<bool>(data_); }
    bool isNumber() const { return std::holds_alternative<double>(data_); }
    bool isString() const { return std::holds_alternative<std::string>(data_); }
    bool isArray() const { return std::holds_alternative<Array>(data_); }
    bool isObject() const { return std::holds_alternative<Object>(data_); }

    bool asBool(bool fallback = false) const {
        return isBool() ? std::get<bool>(data_) : fallback;
    }
    double asDouble(double fallback = 0.0) const {
        return isNumber() ? std::get<double>(data_) : fallback;
    }
    int64_t asInt64(int64_t fallback = 0) const {
        return isNumber() ? static_cast<int64_t>(std::get<double>(data_)) : fallback;
    }
    int asInt(int fallback = 0) const {
        return isNumber() ? static_cast<int>(std::get<double>(data_)) : fallback;
    }
    const std::string& asString() const {
        static const std::string kEmpty;
        return isString() ? std::get<std::string>(data_) : kEmpty;
    }
    const Array& asArray() const {
        static const Array kEmpty;
        return isArray() ? std::get<Array>(data_) : kEmpty;
    }
    Array& asArrayMut() { return std::get<Array>(data_); }
    const Object& asObject() const {
        static const Object kEmpty;
        return isObject() ? std::get<Object>(data_) : kEmpty;
    }
    Object& asObjectMut() { return std::get<Object>(data_); }

    bool contains(const std::string& key) const {
        if (!isObject()) return false;
        const auto& obj = std::get<Object>(data_);
        return obj.find(key) != obj.end();
    }

    const JsonValue& at(const std::string& key) const {
        static const JsonValue kNull;
        if (!isObject()) return kNull;
        const auto& obj = std::get<Object>(data_);
        auto it = obj.find(key);
        return it == obj.end() ? kNull : it->second;
    }

    JsonValue& operator[](const std::string& key) {
        if (!isObject()) data_ = Object{};
        return std::get<Object>(data_)[key];
    }

    static JsonValue parse(const std::string& input);
    static std::string escapeString(const std::string& input);
    std::string dump(bool pretty = false, int indent = 0) const;

private:
    Storage data_;
};

}  // namespace quantariat
