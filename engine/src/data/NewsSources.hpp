#pragma once

#include "data/MarketData.hpp"

#include <string>
#include <vector>

namespace quantariat {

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
    std::vector<Headline> fetchHeadlines(const std::string& ticker, int64_t sinceUnix) override;

    static std::vector<Headline> parseRssXml(const std::string& xmlBody,
                                             const std::string& tickerFilter,
                                             int64_t fetchedAt);

private:
    std::vector<std::string> feedUrls_;
    HttpGetFn httpGet_;
};

}  // namespace quantariat
