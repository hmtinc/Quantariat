#include "data/YahooSource.hpp"

#include "core/Clock.hpp"
#include "core/Json.hpp"

#include <array>
#include <chrono>
#include <cstdio>
#include <sstream>
#include <thread>

namespace quantariat {

void TokenBucketRateLimiter::refill() {
    auto now = std::chrono::steady_clock::now();
    double elapsed = std::chrono::duration<double>(now - lastRefill_).count();
    if (elapsed > 0.0) {
        tokens_ = std::min(burst_, tokens_ + elapsed * rate_);
        lastRefill_ = now;
    }
}

bool TokenBucketRateLimiter::tryAcquire() {
    refill();
    if (tokens_ >= 1.0) {
        tokens_ -= 1.0;
        return true;
    }
    return false;
}

void TokenBucketRateLimiter::waitAndAcquire() {
    while (!tryAcquire()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
}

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

std::string intervalForTimeframe(const std::string& timeframe) {
    if (timeframe == "1h" || timeframe == "60m") return "60m";
    if (timeframe == "15m") return "15m";
    if (timeframe == "5m") return "5m";
    return "1d";
}

}  // namespace

YahooSource::YahooSource(double requestsPerSec, int maxRetries, HttpGetFn httpGet)
    : limiter_(requestsPerSec, std::max(1.0, requestsPerSec * 2.0)),
      maxRetries_(std::max(1, maxRetries)),
      httpGet_(httpGet ? std::move(httpGet) : HttpGetFn(defaultCurlGet)) {}

HttpResponse YahooSource::defaultCurlGet(const std::string& url) {
    HttpResponse resp;
    const std::string cmd =
        "curl -sS -L --max-time 15 -A 'Mozilla/5.0 Quantariat/0.1' "
        "-w '\\n%{http_code}' " + shellQuote(url) + " 2>&1";

    FILE* pipe = popen(cmd.c_str(), "r");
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
        std::string codeStr = full.substr(nl + 1);
        try {
            resp.statusCode = std::stoi(codeStr);
            resp.body = full.substr(0, nl);
        } catch (...) {
            resp.body = full;
        }
    } else {
        resp.body = full;
    }
    return resp;
}

HttpResponse YahooSource::fetchWithRetry(const std::string& url) {
    HttpResponse last;
    for (int attempt = 0; attempt < maxRetries_; ++attempt) {
        limiter_.waitAndAcquire();
        last = httpGet_(url);
        if (last.statusCode >= 200 && last.statusCode < 300) {
            return last;
        }
        if (last.statusCode != 429 && last.statusCode < 500 && last.statusCode != 0) {
            return last;
        }
        if (attempt + 1 < maxRetries_) {
            int backoffMs = 200 * (1 << attempt);
            std::this_thread::sleep_for(std::chrono::milliseconds(backoffMs));
        }
    }
    return last;
}

std::vector<Candle> YahooSource::parseChartJson(const std::string& jsonBody, int64_t sinceUnix) {
    std::vector<Candle> candles;
    JsonValue root = JsonValue::parse(jsonBody);
    const auto& results = root.at("chart").at("result").asArray();
    if (results.empty()) return candles;

    const auto& r0 = results[0];
    const auto& timestamps = r0.at("timestamp").asArray();
    const auto& quotes = r0.at("indicators").at("quote").asArray();
    if (timestamps.empty() || quotes.empty()) return candles;

    const auto& q0 = quotes[0];
    const auto& opens = q0.at("open").asArray();
    const auto& highs = q0.at("high").asArray();
    const auto& lows = q0.at("low").asArray();
    const auto& closes = q0.at("close").asArray();
    const auto& volumes = q0.at("volume").asArray();

    for (size_t i = 0; i < timestamps.size(); ++i) {
        if (i >= opens.size() || i >= highs.size() || i >= lows.size() ||
            i >= closes.size() || i >= volumes.size()) {
            break;
        }
        if (timestamps[i].isNull() || opens[i].isNull() || highs[i].isNull() ||
            lows[i].isNull() || closes[i].isNull()) {
            continue;
        }
        int64_t t = timestamps[i].asInt64();
        if (t < sinceUnix) continue;

        Candle c;
        c.t = t;
        c.o = opens[i].asDouble();
        c.h = highs[i].asDouble();
        c.l = lows[i].asDouble();
        c.c = closes[i].asDouble();
        c.v = volumes[i].isNull() ? 0.0 : volumes[i].asDouble();
        candles.push_back(c);
    }

    return candles;
}

std::vector<std::string> YahooSource::parseScreenerJson(const std::string& jsonBody) {
    std::vector<std::string> tickers;
    JsonValue root = JsonValue::parse(jsonBody);
    const auto& results = root.at("finance").at("result").asArray();
    for (const auto& res : results) {
        for (const auto& q : res.at("quotes").asArray()) {
            const std::string& sym = q.at("symbol").asString();
            if (!sym.empty()) {
                tickers.push_back(sym);
            }
        }
    }
    return tickers;
}

std::vector<Candle> YahooSource::fetchBars(const std::string& ticker,
                                           const std::string& timeframe,
                                           int64_t sinceUnix) {
    const std::string interval = intervalForTimeframe(timeframe);
    const int64_t now = nowUnixSeconds();
    const int64_t p1 = sinceUnix > 0 ? sinceUnix : (now - 90LL * 86400LL);
    const std::string url =
        "https://query1.finance.yahoo.com/v8/finance/chart/" + ticker +
        "?interval=" + interval +
        "&period1=" + std::to_string(p1) +
        "&period2=" + std::to_string(now);

    HttpResponse resp = fetchWithRetry(url);
    if (resp.statusCode < 200 || resp.statusCode >= 300 || resp.body.empty()) {
        return {};
    }
    try {
        return parseChartJson(resp.body, sinceUnix);
    } catch (...) {
        return {};
    }
}

std::vector<std::string> YahooSource::fetchMovers() {
    const std::vector<std::string> scrIds = {"day_gainers", "day_losers", "most_actives"};
    std::vector<std::string> out;
    for (const auto& scrId : scrIds) {
        const std::string url =
            "https://query1.finance.yahoo.com/v1/finance/screener/predefined/saved"
            "?scrIds=" + scrId + "&count=25";
        HttpResponse resp = fetchWithRetry(url);
        if (resp.statusCode >= 200 && resp.statusCode < 300 && !resp.body.empty()) {
            try {
                auto found = parseScreenerJson(resp.body);
                out.insert(out.end(), found.begin(), found.end());
            } catch (...) {
            }
        }
    }
    return out;
}

}  // namespace quantariat
