#pragma once

#include "data/MarketData.hpp"

#include <cstdint>
#include <optional>
#include <string>

namespace quantariat {

struct OptionsSnapshot {
    std::string ticker;
    std::string provider = "yahoo";
    int64_t snapshotTime = 0;
    int64_t expiryTime = 0;
    double underlyingPrice = 0.0;
    int64_t callVolume = 0;
    int64_t putVolume = 0;
    int64_t callOpenInterest = 0;
    int64_t putOpenInterest = 0;
    double putCallRatio = -1.0;   // < 0 when unavailable (e.g. callVolume == 0)
    double atmImpliedVol = -1.0;  // < 0 when unavailable (decimal, e.g. 0.382 == 38.2%)
};

class IOptionsSource {
public:
    virtual ~IOptionsSource() = default;
    virtual std::string providerName() const = 0;
    virtual std::optional<OptionsSnapshot> fetchSummary(const std::string& ticker) = 0;
};

class YahooOptionsSource : public IOptionsSource {
public:
    explicit YahooOptionsSource(std::string cookieJarPath = "", HttpGetFn httpGet = nullptr);

    std::string providerName() const override { return "yahoo"; }
    std::optional<OptionsSnapshot> fetchSummary(const std::string& ticker) override;

    bool lastWasRateLimited() const { return lastRateLimited_; }

    static bool isSupportedTicker(const std::string& ticker);
    static std::optional<OptionsSnapshot> parseOptionsJson(const std::string& ticker,
                                                           const std::string& jsonBody,
                                                           int64_t snapshotTime);

private:
    bool ensureCrumb(bool forceRefresh);
    HttpResponse curlWithCookieJar(const std::string& url, bool writeCookies);

    std::string cookieJarPath_;
    std::string crumb_;
    HttpGetFn httpGet_;
    bool lastRateLimited_ = false;
};

}  // namespace quantariat
