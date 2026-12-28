#pragma once

#include "data/MarketData.hpp"

#include <string>
#include <vector>

namespace quantariat {

class YahooSource : public IMarketDataSource {
public:
    YahooSource(double requestsPerSec = 2.0,
                int maxRetries = 3,
                HttpGetFn httpGet = nullptr);

    std::vector<Candle> fetchBars(const std::string& ticker,
                                  const std::string& timeframe,
                                  int64_t sinceUnix) override;
    std::vector<std::string> fetchMovers() override;

    static std::vector<Candle> parseChartJson(const std::string& jsonBody, int64_t sinceUnix = 0);
    static std::vector<std::string> parseScreenerJson(const std::string& jsonBody);
    static HttpResponse defaultCurlGet(const std::string& url);

private:
    TokenBucketRateLimiter limiter_;
    int maxRetries_;
    HttpGetFn httpGet_;

    HttpResponse fetchWithRetry(const std::string& url);
};

}  // namespace quantariat
