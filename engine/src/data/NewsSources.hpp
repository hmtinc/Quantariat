#pragma once

#include "core/Config.hpp"
#include "data/MarketData.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace quantariat {

struct RssTestResult {
    bool ok = false;
    int itemCount = 0;
    std::vector<std::string> sampleTitles;
    std::string error;
};

class YahooNewsSource : public INewsSource {
public:
    explicit YahooNewsSource(HttpGetFn httpGet = nullptr);
    std::vector<Headline> fetchHeadlines(const std::string& ticker, int64_t sinceUnix) override;

    static std::vector<Headline> parseSearchNewsJson(const std::string& ticker,
                                                     const std::string& jsonBody,
                                                     int64_t sinceUnix,
                                                     int64_t fetchedAt);

private:
    HttpGetFn httpGet_;
};

class RssNewsSource : public INewsSource {
public:
    RssNewsSource(std::vector<std::string> feedUrls, HttpGetFn httpGet = nullptr);
    RssNewsSource(std::vector<RssFeedEntry> feeds, HttpGetFn httpGet = nullptr);
    std::vector<Headline> fetchHeadlines(const std::string& ticker, int64_t sinceUnix) override;

    // Fetch each configured RSS feed ONCE, routing ticker matches to that ticker
    // and unmatched general news items to "MARKET" when includeGeneralMacro is true.
    std::vector<Headline> fetchAllClassified(const std::vector<std::string>& trackedTickers,
                                             int64_t sinceUnix,
                                             bool includeGeneralMacro = true);

    static RssTestResult testFeed(const std::string& feedUrl, HttpGetFn httpGet = nullptr);

    static std::string sanitizeTitle(const std::string& raw, size_t maxLen = 160);
    static bool containsTickerWordBoundary(const std::string& text, const std::string& ticker);
    static std::vector<Headline> parseRssXml(const std::string& xmlBody,
                                             const std::string& tickerFilter,
                                             int64_t fetchedAt);
    static std::vector<Headline> parseRssItems(const std::string& xmlBody,
                                               int64_t fetchedAt,
                                               const std::string& sourceLabel = "rss");

private:
    std::vector<RssFeedEntry> feeds_;
    HttpGetFn httpGet_;
};

}  // namespace quantariat
