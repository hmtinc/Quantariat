#include "core/Json.hpp"

#include <cctype>
#include <cmath>
#include <iomanip>
#include <sstream>
#include <stdexcept>

namespace quantariat {
namespace {

class JsonParser {
public:
    explicit JsonParser(const std::string& input) : s_(input), pos_(0) {}

    JsonValue parseRoot() {
        skipWs();
        JsonValue v = parseValue();
        skipWs();
        if (pos_ != s_.size()) {
            throw std::runtime_error("Unexpected trailing characters in JSON at pos " +
                                     std::to_string(pos_));
        }
        return v;
    }

private:
    const std::string& s_;
    size_t pos_;

    void skipWs() {
        while (pos_ < s_.size() &&
               (s_[pos_] == ' ' || s_[pos_] == '\t' || s_[pos_] == '\n' || s_[pos_] == '\r')) {
            ++pos_;
        }
    }

    char peek() const {
        return pos_ < s_.size() ? s_[pos_] : '\0';
    }

    char get() {
        if (pos_ >= s_.size()) {
            throw std::runtime_error("Unexpected end of JSON input");
        }
        return s_[pos_++];
    }

    void expectLiteral(const char* lit) {
        for (const char* p = lit; *p; ++p) {
            if (get() != *p) {
                throw std::runtime_error(std::string("Invalid JSON literal, expected ") + lit);
            }
        }
    }

    JsonValue parseValue() {
        skipWs();
        char c = peek();
        if (c == '{') return parseObject();
        if (c == '[') return parseArray();
        if (c == '"') return parseString();
        if (c == 't') { expectLiteral("true"); return JsonValue(true); }
        if (c == 'f') { expectLiteral("false"); return JsonValue(false); }
        if (c == 'n') { expectLiteral("null"); return JsonValue(nullptr); }
        if (c == '-' || std::isdigit(static_cast<unsigned char>(c))) return parseNumber();
        throw std::runtime_error(std::string("Unexpected character in JSON: ") + c);
    }

    JsonValue parseObject() {
        get();  // '{'
        JsonValue::Object obj;
        skipWs();
        if (peek() == '}') {
            get();
            return JsonValue(std::move(obj));
        }
        while (true) {
            skipWs();
            if (peek() != '"') {
                throw std::runtime_error("Expected string key in JSON object");
            }
            std::string key = parseRawString();
            skipWs();
            if (get() != ':') {
                throw std::runtime_error("Expected ':' after key in JSON object");
            }
            obj[std::move(key)] = parseValue();
            skipWs();
            char next = get();
            if (next == '}') break;
            if (next != ',') {
                throw std::runtime_error("Expected ',' or '}' in JSON object");
            }
        }
        return JsonValue(std::move(obj));
    }

    JsonValue parseArray() {
        get();  // '['
        JsonValue::Array arr;
        skipWs();
        if (peek() == ']') {
            get();
            return JsonValue(std::move(arr));
        }
        while (true) {
            arr.push_back(parseValue());
            skipWs();
            char next = get();
            if (next == ']') break;
            if (next != ',') {
                throw std::runtime_error("Expected ',' or ']' in JSON array");
            }
        }
        return JsonValue(std::move(arr));
    }

    std::string parseRawString() {
        get();  // '"'
        std::string out;
        while (true) {
            char c = get();
            if (c == '"') break;
            if (c == '\\') {
                char esc = get();
                switch (esc) {
                    case '"':  out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/':  out.push_back('/'); break;
                    case 'b':  out.push_back('\b'); break;
                    case 'f':  out.push_back('\f'); break;
                    case 'n':  out.push_back('\n'); break;
                    case 'r':  out.push_back('\r'); break;
                    case 't':  out.push_back('\t'); break;
                    case 'u': {
                        unsigned code = 0;
                        for (int i = 0; i < 4; ++i) {
                            char h = get();
                            code <<= 4;
                            if (h >= '0' && h <= '9') code |= static_cast<unsigned>(h - '0');
                            else if (h >= 'a' && h <= 'f') code |= static_cast<unsigned>(10 + h - 'a');
                            else if (h >= 'A' && h <= 'F') code |= static_cast<unsigned>(10 + h - 'A');
                            else throw std::runtime_error("Invalid hex escape in JSON string");
                        }
                        if (code < 0x80) {
                            out.push_back(static_cast<char>(code));
                        } else if (code < 0x800) {
                            out.push_back(static_cast<char>(0xC0 | (code >> 6)));
                            out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
                        } else {
                            out.push_back(static_cast<char>(0xE0 | (code >> 12)));
                            out.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
                            out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
                        }
                        break;
                    }
                    default:
                        throw std::runtime_error("Invalid escape sequence in JSON string");
                }
            } else {
                out.push_back(c);
            }
        }
        return out;
    }

    JsonValue parseString() {
        return JsonValue(parseRawString());
    }

    JsonValue parseNumber() {
        size_t start = pos_;
        if (peek() == '-') ++pos_;
        while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_]))) ++pos_;
        if (pos_ < s_.size() && s_[pos_] == '.') {
            ++pos_;
            while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_]))) ++pos_;
        }
        if (pos_ < s_.size() && (s_[pos_] == 'e' || s_[pos_] == 'E')) {
            ++pos_;
            if (pos_ < s_.size() && (s_[pos_] == '+' || s_[pos_] == '-')) ++pos_;
            while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_]))) ++pos_;
        }
        return JsonValue(std::stod(s_.substr(start, pos_ - start)));
    }
};

}  // namespace

JsonValue JsonValue::parse(const std::string& input) {
    JsonParser parser(input);
    return parser.parseRoot();
}

std::string JsonValue::escapeString(const std::string& input) {
    std::ostringstream oss;
    for (unsigned char c : input) {
        switch (c) {
            case '"':  oss << "\\\""; break;
            case '\\': oss << "\\\\"; break;
            case '\b': oss << "\\b"; break;
            case '\f': oss << "\\f"; break;
            case '\n': oss << "\\n"; break;
            case '\r': oss << "\\r"; break;
            case '\t': oss << "\\t"; break;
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

std::string JsonValue::dump(bool pretty, int indent) const {
    auto pad = [&](int depth) {
        return pretty ? std::string(static_cast<size_t>(depth * 2), ' ') : std::string();
    };
    const std::string nl = pretty ? "\n" : "";

    if (isNull()) return "null";
    if (isBool()) return std::get<bool>(data_) ? "true" : "false";
    if (isNumber()) {
        double v = std::get<double>(data_);
        if (!std::isfinite(v)) return "null";
        std::ostringstream oss;
        if (std::floor(v) == v && std::fabs(v) < 1e15) {
            oss << static_cast<int64_t>(v);
        } else {
            oss << std::setprecision(10) << v;
        }
        return oss.str();
    }
    if (isString()) {
        return "\"" + escapeString(std::get<std::string>(data_)) + "\"";
    }
    if (isArray()) {
        const auto& arr = std::get<Array>(data_);
        if (arr.empty()) return "[]";
        std::ostringstream oss;
        oss << "[" << nl;
        for (size_t i = 0; i < arr.size(); ++i) {
            oss << pad(indent + 1) << arr[i].dump(pretty, indent + 1);
            if (i + 1 < arr.size()) oss << ",";
            oss << nl;
        }
        oss << pad(indent) << "]";
        return oss.str();
    }
    const auto& obj = std::get<Object>(data_);
    if (obj.empty()) return "{}";
    std::ostringstream oss;
    oss << "{" << nl;
    size_t i = 0;
    for (const auto& [k, v] : obj) {
        oss << pad(indent + 1) << "\"" << escapeString(k) << "\":"
            << (pretty ? " " : "") << v.dump(pretty, indent + 1);
        if (++i < obj.size()) oss << ",";
        oss << nl;
    }
    oss << pad(indent) << "}";
    return oss.str();
}

}  // namespace quantariat
