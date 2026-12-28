#include "data/NewsSources.hpp"

#include "core/Clock.hpp"
#include "core/Json.hpp"
#include "data/YahooSource.hpp"

#include <algorithm>
#include <cctype>

namespace quantariat {
namespace {

std::string toUpper(const std::string& s) {
    std::string out = s;
    std::transform(out.begin(), out.end(), out.begin(),
                   [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    return out;
}

std::string extractTag(const std::string& xml, const std::string& tag, size_t startPos) {
    std::string open = "<" + tag + ">";
    std::string close = "</" + tag + ">";
    size_t a = xml.find(open, startPos);
    if (a == std::string::npos) return "";
    a += open.size();
    size_t b = xml.find(close, a);
    if (b == std::string::npos) return "";
    std::string val = xml.substr(a, b - a);
    const std::string cdataOpen = "<![CDATA[";
    const std::string cdataClose = "]]>";
    if (val.size() >= cdataOpen.size() + cdataClose.size() &&
        val.compare(0, cdataOpen.size(), cdataOpen) == 0 &&
        val.compare(val.size() - cdataClose.size(), cdataClose.size(), cdataClose) == 0) {
        val = val.substr(cdataOpen.size(), val.size() - cdataOpen.size() - cdataClose.size());
    }
    return val;
}

}  // namespace

YahooNewsSource::YahooNewsSource(HttpGetFn httpGet)
    : httpGet_(httpGet ? std::move(httpGet) : HttpGetFn(YahooSource::defaultCurlGet)) {}

std::vector<Headline> YahooNewsSource::parseSearchNewsJson(const std::string& ticker,
                                                           const std::string& jsonBody,
                                                           int64_t sinceUnix,
                                                           int64_t fetchedAt) {
    std::vector<Headline> out;
    JsonValue root = JsonValue::parse(jsonBody);
    for (const auto& item : root.at("news").asArray()) {
        int64_t pub = item.at("providerPublishTime").asInt64();
        if (pub < sinceUnix) continue;
        const std::string& title = item.at("title").asString();
        const std::string& url = item.at("link").asString();
        if (title.empty() || url.empty()) continue;

        Headline h;
        h.ticker = ticker;
        h.source = "yahoo";
        h.title = title;
        h.url = url;
        h.publishedAt = pub;
        h.fetchedAt = fetchedAt;
        out.push_back(std::move(h));
    }
    return out;
}

std::vector<Headline> YahooNewsSource::fetchHeadlines(const std::string& ticker,
                                                      int64_t sinceUnix) {
    const std::string url =
        "https://query1.finance.yahoo.com/v1/finance/search?q=" + ticker + "&newsCount=15";
    HttpResponse resp = httpGet_(url);
    if (resp.statusCode < 200 || resp.statusCode >= 300 || resp.body.empty()) {
        return {};
    }
    try {
        return parseSearchNewsJson(ticker, resp.body, sinceUnix, nowUnixSeconds());
    } catch (...) {
        return {};
    }
}

RssNewsSource::RssNewsSource(std::vector<std::string> feedUrls, HttpGetFn httpGet)
    : feedUrls_(std::move(feedUrls)),
      httpGet_(httpGet ? std::move(httpGet) : HttpGetFn(YahooSource::defaultCurlGet)) {}

std::vector<Headline> RssNewsSource::parseRssXml(const std::string& xmlBody,
                                                 const std::string& tickerFilter,
                                                 int64_t fetchedAt) {
    std::vector<Headline> out;
    const std::string needle = toUpper(tickerFilter);
    size_t pos = 0;
    while (true) {
        size_t itemStart = xmlBody.find("<item>", pos);
        if (itemStart == std::string::npos) break;
        size_t itemEnd = xmlBody.find("</item>", itemStart);
        if (itemEnd == std::string::npos) break;
        std::string chunk = xmlBody.substr(itemStart, itemEnd - itemStart);
        pos = itemEnd + 7;

        std::string title = extractTag(chunk, "title", 0);
        std::string link = extractTag(chunk, "link", 0);
        if (title.empty() || link.empty()) continue;

        if (!needle.empty() && toUpper(title).find(needle) == std::string::npos) {
            continue;
        }

        Headline h;
        h.ticker = tickerFilter;
        h.source = "rss";
        h.title = std::move(title);
        h.url = std::move(link);
        h.publishedAt = fetchedAt;
        h.fetchedAt = fetchedAt;
        out.push_back(std::move(h));
    }
    return out;
}

std::vector<Headline> RssNewsSource::fetchHeadlines(const std::string& ticker,
                                                    int64_t /*sinceUnix*/) {
    std::vector<Headline> all;
    const int64_t now = nowUnixSeconds();
    for (const auto& feed : feedUrls_) {
        HttpResponse resp = httpGet_(feed);
        if (resp.statusCode >= 200 && resp.statusCode < 300 && !resp.body.empty()) {
            auto parsed = parseRssXml(resp.body, ticker, now);
            all.insert(all.end(), parsed.begin(), parsed.end());
        }
    }
    return all;
}

}  // namespace quantariat
