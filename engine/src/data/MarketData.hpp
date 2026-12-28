#pragma once

#include "core/Types.hpp"

#include <chrono>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace quantariat {

struct Headline {
    std::string ticker;
    std::string source;  // "yahoo" | "rss"
    std::string title;
    std::string url;
    int64_t publishedAt = 0;
    int64_t fetchedAt = 0;
};

struct UniverseEntry {
    std::string ticker;
    std::string exchange;  // "NYSE" | "NASDAQ" | "TSX"
    TickerTier tier = TickerTier::Cold;
    double avgDollarVol = 0.0;
    bool active = true;
    int64_t lastPolledAt = 0;
};

struct HttpResponse {
    int statusCode = 0;
    std::string body;
    std::string error;
};

using HttpGetFn = std::function<HttpResponse(const std::string& url)>;

// Simple deterministic token-bucket rate limiter (no sleeps required in tests when disabled).
class TokenBucketRateLimiter {
public:
    TokenBucketRateLimiter(double requestsPerSecond = 2.0, double burst = 4.0)
        : rate_(requestsPerSecond),
          burst_(burst),
          tokens_(burst),
          lastRefill_(std::chrono::steady_clock::now()) {}

    bool tryAcquire();
    void waitAndAcquire();

private:
    double rate_;
    double burst_;
    double tokens_;
    std::chrono::steady_clock::time_point lastRefill_;

    void refill();
};

class IMarketDataSource {
public:
    virtual ~IMarketDataSource() = default;
    virtual std::vector<Candle> fetchBars(const std::string& ticker,
                                          const std::string& timeframe,
                                          int64_t sinceUnix) = 0;
    virtual std::vector<std::string> fetchMovers() = 0;
};

class INewsSource {
public:
    virtual ~INewsSource() = default;
    virtual std::vector<Headline> fetchHeadlines(const std::string& ticker,
                                                 int64_t sinceUnix) = 0;
};

}  // namespace quantariat
