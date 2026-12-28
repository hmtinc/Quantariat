#include "data/OptionsSource.hpp"

#include "core/Clock.hpp"
#include "core/Json.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <limits>
#include <sstream>

namespace quantariat {
namespace {

std::string shellQuote(const std::string& s) {
    std::string out = "'";
    for (char c : s) {
        if (c == '\'') out += "'\\''";
        else out += c;
    }
    out += "'";
    return out;
}

std::string urlEncodeParam(const std::string& s) {
    static const char* kHex = "0123456789ABCDEF";
    std::string out;
    out.reserve(s.size() * 2);
    for (unsigned char c : s) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            out.push_back(static_cast<char>(c));
        } else {
            out.push_back('%');
            out.push_back(kHex[(c >> 4) & 0x0F]);
            out.push_back(kHex[c & 0x0F]);
        }
    }
    return out;
}

std::string trimCopy(const std::string& s) {
    size_t a = 0;
    while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    size_t b = s.size();
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

int64_t safeInt64Field(const JsonValue& obj, const std::string& key) {
    if (!obj.isObject() || !obj.contains(key)) return 0;
    const auto& v = obj.at(key);
    if (v.isNull()) return 0;
    return std::max<int64_t>(0, v.asInt64(0));
}

double safeDoubleField(const JsonValue& obj, const std::string& key, double fallback = 0.0) {
    if (!obj.isObject() || !obj.contains(key)) return fallback;
    const auto& v = obj.at(key);
    if (v.isNull()) return fallback;
    return v.asDouble(fallback);
}

}  // namespace

YahooOptionsSource::YahooOptionsSource(std::string cookieJarPath, HttpGetFn httpGet)
    : cookieJarPath_(std::move(cookieJarPath)),
      httpGet_(std::move(httpGet)) {
    if (cookieJarPath_.empty()) {
        cookieJarPath_ = (std::filesystem::temp_directory_path() / "quantariat_yahoo_cookies.txt").string();
    }
}

bool YahooOptionsSource::isSupportedTicker(const std::string& ticker) {
    if (ticker.empty()) return false;
    std::string up = ticker;
    std::transform(up.begin(), up.end(), up.begin(),
                   [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    // Skip TSX (.TO), FX pairs (=X), and internal MARKET sentinel.
    if (up == "MARKET") return false;
    if (up.size() > 3 && up.substr(up.size() - 3) == ".TO") return false;
    if (up.find('=') != std::string::npos) return false;
    return true;
}

HttpResponse YahooOptionsSource::curlWithCookieJar(const std::string& url, bool writeCookies) {
    if (httpGet_) {
        return httpGet_(url);
    }
    HttpResponse resp;
    std::ostringstream cmd;
    cmd << "curl -sS -L --max-time 15 "
        << "-A 'Mozilla/5.0 (Macintosh; Intel Mac OS X 10_15_7) AppleWebKit/537.36' ";
    if (writeCookies) {
        cmd << "-c " << shellQuote(cookieJarPath_) << " ";
    } else {
        cmd << "-b " << shellQuote(cookieJarPath_) << " -c " << shellQuote(cookieJarPath_) << " ";
    }
    cmd << "-w '\\n%{http_code}' " << shellQuote(url) << " 2>&1";

    FILE* pipe = popen(cmd.str().c_str(), "r");
    if (!pipe) {
        resp.error = "Failed to spawn curl";
        return resp;
    }

    std::array<char, 4096> buf{};
    std::ostringstream oss;
    while (fgets(buf.data(), static_cast<int>(buf.size()), pipe) != nullptr) {
        oss << buf.data();
    }
    int rc = pclose(pipe);
    std::string full = oss.str();

    if (rc != 0) {
        resp.error = full.empty() ? "curl failed" : full;
        return resp;
    }

    size_t nl = full.find_last_of('\n');
    if (nl != std::string::npos) {
        resp.body = full.substr(0, nl);
        try {
            resp.statusCode = std::stoi(full.substr(nl + 1));
        } catch (...) {
            resp.statusCode = 0;
        }
    } else {
        resp.body = full;
    }
    return resp;
}

bool YahooOptionsSource::ensureCrumb(bool forceRefresh) {
    if (!forceRefresh && !crumb_.empty()) {
        return true;
    }
    if (httpGet_) {
        // Injected HTTP client (unit tests): fetch crumb directly via mock if desired.
        auto r = httpGet_("https://query1.finance.yahoo.com/v1/test/getcrumb");
        if (r.statusCode >= 200 && r.statusCode < 300) {
            crumb_ = trimCopy(r.body);
            return !crumb_.empty();
        }
        crumb_ = "testcrumb";
        return true;
    }

    // 1. Seed session cookie from fc.yahoo.com (often returns 404 while setting Set-Cookie).
    (void)curlWithCookieJar("https://fc.yahoo.com", true);

    // 2. Request crumb using that cookie jar.
    HttpResponse resp = curlWithCookieJar("https://query1.finance.yahoo.com/v1/test/getcrumb", false);
    if (resp.statusCode >= 200 && resp.statusCode < 300) {
        std::string c = trimCopy(resp.body);
        if (!c.empty() && c.find("Too Many Requests") == std::string::npos && c.find('{') == std::string::npos) {
            crumb_ = c;
            return true;
        }
    }
    if (resp.statusCode == 429) {
        lastRateLimited_ = true;
    }
    crumb_.clear();
    return false;
}

std::optional<OptionsSnapshot> YahooOptionsSource::parseOptionsJson(const std::string& ticker,
                                                                    const std::string& jsonBody,
                                                                    int64_t snapshotTime) {
    try {
        JsonValue root = JsonValue::parse(jsonBody);
        if (!root.isObject() || !root.contains("optionChain")) return std::nullopt;
        const auto& chain = root.at("optionChain");
        if (!chain.isObject() || !chain.contains("result") || !chain.at("result").isArray()) {
            return std::nullopt;
        }
        const auto& results = chain.at("result").asArray();
        if (results.empty()) return std::nullopt;

        const auto& first = results[0];
        if (!first.isObject() || !first.contains("options") || !first.at("options").isArray()) {
            return std::nullopt;
        }
        const auto& optArr = first.at("options").asArray();
        if (optArr.empty()) return std::nullopt;

        double spot = 0.0;
        if (first.contains("quote") && first.at("quote").isObject()) {
            spot = safeDoubleField(first.at("quote"), "regularMarketPrice", 0.0);
        }

        const auto& nearest = optArr[0];
        if (!nearest.isObject()) return std::nullopt;

        OptionsSnapshot snap;
        snap.ticker = ticker;
        snap.provider = "yahoo";
        snap.snapshotTime = snapshotTime;
        snap.expiryTime = safeInt64Field(nearest, "expirationDate");
        snap.underlyingPrice = spot;

        double bestStrikeDiff = std::numeric_limits<double>::max();
        double atmIvSum = 0.0;
        int atmIvCount = 0;

        auto accumulateSide = [&](const std::string& sideKey, int64_t& outVol, int64_t& outOi) {
            if (!nearest.contains(sideKey) || !nearest.at(sideKey).isArray()) return;
            for (const auto& c : nearest.at(sideKey).asArray()) {
                if (!c.isObject()) continue;
                outVol += safeInt64Field(c, "volume");
                outOi += safeInt64Field(c, "openInterest");
                double strike = safeDoubleField(c, "strike", 0.0);
                double iv = safeDoubleField(c, "impliedVolatility", -1.0);
                if (spot > 0.0 && strike > 0.0 && iv > 0.0 && iv < 10.0) {
                    double diff = std::abs(strike - spot);
                    if (diff + 1e-6 < bestStrikeDiff) {
                        bestStrikeDiff = diff;
                        atmIvSum = iv;
                        atmIvCount = 1;
                    } else if (std::abs(diff - bestStrikeDiff) <= 1e-6) {
                        atmIvSum += iv;
                        ++atmIvCount;
                    }
                }
            }
        };

        accumulateSide("calls", snap.callVolume, snap.callOpenInterest);
        accumulateSide("puts", snap.putVolume, snap.putOpenInterest);

        if (snap.callVolume > 0) {
            snap.putCallRatio = static_cast<double>(snap.putVolume) / static_cast<double>(snap.callVolume);
        } else {
            snap.putCallRatio = -1.0;
        }
        if (atmIvCount > 0) {
            snap.atmImpliedVol = atmIvSum / static_cast<double>(atmIvCount);
        } else {
            snap.atmImpliedVol = -1.0;
        }

        // If neither volume nor OI nor expiry exists, treat as empty/unavailable.
        if (snap.callVolume == 0 && snap.putVolume == 0 &&
            snap.callOpenInterest == 0 && snap.putOpenInterest == 0 &&
            snap.expiryTime == 0) {
            return std::nullopt;
        }
        return snap;
    } catch (...) {
        return std::nullopt;
    }
}

std::optional<OptionsSnapshot> YahooOptionsSource::fetchSummary(const std::string& ticker) {
    lastRateLimited_ = false;
    if (!isSupportedTicker(ticker)) {
        return std::nullopt;
    }

    auto fetchOnce = [&](bool forceCrumb) -> HttpResponse {
        if (!ensureCrumb(forceCrumb)) {
            return {0, "", "Failed to obtain Yahoo crumb"};
        }
        const std::string url =
            "https://query1.finance.yahoo.com/v7/finance/options/" +
            urlEncodeParam(ticker) + "?crumb=" + urlEncodeParam(crumb_);
        return curlWithCookieJar(url, false);
    };

    HttpResponse resp = fetchOnce(false);
    if (resp.statusCode == 401 || resp.statusCode == 403) {
        resp = fetchOnce(true);
    }
    if (resp.statusCode == 429) {
        lastRateLimited_ = true;
        return std::nullopt;
    }
    if (resp.statusCode < 200 || resp.statusCode >= 300 || resp.body.empty()) {
        return std::nullopt;
    }
    return parseOptionsJson(ticker, resp.body, nowUnixSeconds());
}

}  // namespace quantariat
