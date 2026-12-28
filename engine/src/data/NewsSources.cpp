#include "data/NewsSources.hpp"

#include "core/Clock.hpp"
#include "core/Json.hpp"
#include "data/YahooSource.hpp"

#include <algorithm>
#include <cctype>
#include <set>

namespace quantariat {
namespace {

std::string toUpper(const std::string& s) {
    std::string out = s;
    std::transform(out.begin(), out.end(), out.begin(),
                   [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    return out;
}

std::string toLower(const std::string& s) {
    std::string out = s;
    std::transform(out.begin(), out.end(), out.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

bool isWordChar(unsigned char c) {
    return std::isalnum(c) != 0 || c == '.';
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

std::string trimCopy(const std::string& s) {
    size_t a = 0;
    while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    size_t b = s.size();
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

}  // namespace

std::string RssNewsSource::sanitizeTitle(const std::string& raw, size_t maxLen) {
    // Strip inline HTML tags and collapse whitespace/newlines.
    std::string stripped;
    stripped.reserve(raw.size());
    bool inTag = false;
    bool prevSpace = false;
    for (unsigned char ch : raw) {
        if (ch == '<') {
            inTag = true;
            continue;
        }
        if (ch == '>') {
            inTag = false;
            continue;
        }
        if (inTag) continue;
        if (ch == '\r' || ch == '\n' || ch == '\t' || std::isspace(ch)) {
            if (!prevSpace && !stripped.empty()) {
                stripped.push_back(' ');
                prevSpace = true;
            }
            continue;
        }
        stripped.push_back(static_cast<char>(ch));
        prevSpace = false;
    }
    stripped = trimCopy(stripped);
    if (maxLen > 3 && stripped.size() > maxLen) {
        stripped = stripped.substr(0, maxLen - 3) + "...";
    }
    return stripped;
}

bool RssNewsSource::containsTickerWordBoundary(const std::string& text, const std::string& ticker) {
    if (ticker.empty()) return false;
    const std::string hay = toUpper(text);
    const std::string needle = toUpper(ticker);
    size_t pos = 0;
    while ((pos = hay.find(needle, pos)) != std::string::npos) {
        bool leftOk = (pos == 0) || !isWordChar(static_cast<unsigned char>(hay[pos - 1]));
        size_t endPos = pos + needle.size();
        bool rightOk = (endPos >= hay.size()) || !isWordChar(static_cast<unsigned char>(hay[endPos]));
        if (leftOk && rightOk) return true;
        pos += needle.size();
    }
    return false;
}

YahooNewsSource::YahooNewsSource(HttpGetFn httpGet)
    : httpGet_(httpGet ? std::move(httpGet) : HttpGetFn(YahooSource::defaultCurlGet)) {}

std::vector<Headline> YahooNewsSource::parseSearchNewsJson(const std::string& ticker,
                                                           const std::string& jsonBody,
                                                           int64_t sinceUnix,
                                                           int64_t fetchedAt) {
    std::vector<Headline> out;
    JsonValue root = JsonValue::parse(jsonBody);
    std::set<std::string> seenTitles;
    for (const auto& item : root.at("news").asArray()) {
        int64_t pub = item.at("providerPublishTime").asInt64();
        if (pub < sinceUnix) continue;
        std::string title = RssNewsSource::sanitizeTitle(item.at("title").asString(), 160);
        std::string url = trimCopy(item.at("link").asString());
        if (title.empty() || url.empty()) continue;
        if (!seenTitles.insert(toLower(title)).second) continue;

        Headline h;
        h.ticker = ticker;
        h.source = "yahoo";
        h.title = std::move(title);
        h.url = std::move(url);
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
    : httpGet_(httpGet ? std::move(httpGet) : HttpGetFn(YahooSource::defaultCurlGet)) {
    for (auto& u : feedUrls) {
        feeds_.push_back({std::move(u), ""});
    }
}

RssNewsSource::RssNewsSource(std::vector<RssFeedEntry> feeds, HttpGetFn httpGet)
    : feeds_(std::move(feeds)),
      httpGet_(httpGet ? std::move(httpGet) : HttpGetFn(YahooSource::defaultCurlGet)) {}

std::vector<Headline> RssNewsSource::parseRssItems(const std::string& xmlBody,
                                                   int64_t fetchedAt,
                                                   const std::string& sourceLabel) {
    std::vector<Headline> out;
    std::set<std::string> seenTitles;
    size_t pos = 0;
    while (true) {
        size_t itemStart = xmlBody.find("<item", pos);
        if (itemStart == std::string::npos) break;
        size_t openEnd = xmlBody.find('>', itemStart);
        if (openEnd == std::string::npos) break;
        size_t itemEnd = xmlBody.find("</item>", openEnd);
        if (itemEnd == std::string::npos) break;
        std::string chunk = xmlBody.substr(openEnd + 1, itemEnd - openEnd - 1);
        pos = itemEnd + 7;

        std::string title = sanitizeTitle(extractTag(chunk, "title", 0), 160);
        std::string link = trimCopy(extractTag(chunk, "link", 0));
        if (title.empty() || link.empty()) continue;
        if (!seenTitles.insert(toLower(title)).second) continue;

        Headline h;
        h.ticker = "MARKET";
        h.source = sourceLabel.empty() ? "rss" : sourceLabel;
        h.title = std::move(title);
        h.url = std::move(link);
        h.publishedAt = fetchedAt;
        h.fetchedAt = fetchedAt;
        out.push_back(std::move(h));
    }
    return out;
}

std::vector<Headline> RssNewsSource::parseRssXml(const std::string& xmlBody,
                                                 const std::string& tickerFilter,
                                                 int64_t fetchedAt) {
    auto items = parseRssItems(xmlBody, fetchedAt, "rss");
    if (tickerFilter.empty()) return items;
    std::vector<Headline> out;
    for (auto& h : items) {
        if (containsTickerWordBoundary(h.title, tickerFilter)) {
            h.ticker = tickerFilter;
            out.push_back(std::move(h));
        }
    }
    return out;
}

std::vector<Headline> RssNewsSource::fetchHeadlines(const std::string& ticker,
                                                    int64_t /*sinceUnix*/) {
    std::vector<Headline> all;
    const int64_t now = nowUnixSeconds();
    for (const auto& feed : feeds_) {
        HttpResponse resp = httpGet_(feed.url);
        if (resp.statusCode >= 200 && resp.statusCode < 300 && !resp.body.empty()) {
            const std::string label = feed.tag.empty() ? "rss" : ("rss:" + feed.tag);
            auto items = parseRssItems(resp.body, now, label);
            for (auto& h : items) {
                if (ticker.empty() || containsTickerWordBoundary(h.title, ticker)) {
                    h.ticker = ticker.empty() ? "MARKET" : ticker;
                    all.push_back(std::move(h));
                }
            }
        }
    }
    return all;
}

std::vector<Headline> RssNewsSource::fetchAllClassified(
    const std::vector<std::string>& trackedTickers,
    int64_t /*sinceUnix*/,
    bool includeGeneralMacro) {
    std::vector<Headline> out;
    std::set<std::string> seenKey;
    const int64_t now = nowUnixSeconds();

    for (const auto& feed : feeds_) {
        if (feed.url.empty()) continue;
        HttpResponse resp = httpGet_(feed.url);
        if (resp.statusCode < 200 || resp.statusCode >= 300 || resp.body.empty()) continue;

        const std::string cleanTag = sanitizeTitle(feed.tag, 40);
        const std::string label = cleanTag.empty() ? "rss" : ("rss:" + cleanTag);
        auto items = parseRssItems(resp.body, now, label);
        for (const auto& item : items) {
            bool matchedAny = false;
            const std::string normTitle = toLower(item.title);
            for (const auto& ticker : trackedTickers) {
                if (ticker.empty() || ticker == "MARKET") continue;
                if (containsTickerWordBoundary(item.title, ticker)) {
                    const std::string key = ticker + "|" + normTitle;
                    if (seenKey.insert(key).second) {
                        Headline copy = item;
                        copy.ticker = ticker;
                        out.push_back(std::move(copy));
                    }
                    matchedAny = true;
                }
            }
            if (!matchedAny && includeGeneralMacro) {
                const std::string key = "MARKET|" + normTitle;
                if (seenKey.insert(key).second) {
                    Headline copy = item;
                    copy.ticker = "MARKET";
                    out.push_back(std::move(copy));
                }
            }
        }
    }
    return out;
}

RssTestResult RssNewsSource::testFeed(const std::string& feedUrl, HttpGetFn httpGet) {
    RssTestResult res;
    if (feedUrl.rfind("http://", 0) != 0 && feedUrl.rfind("https://", 0) != 0) {
        res.error = "Feed URL must start with http:// or https://";
        return res;
    }
    HttpGetFn getter = httpGet ? std::move(httpGet) : HttpGetFn(YahooSource::defaultCurlGet);
    HttpResponse resp = getter(feedUrl);
    if (resp.statusCode < 200 || resp.statusCode >= 300 || resp.body.empty()) {
        res.error = "HTTP " + std::to_string(resp.statusCode) +
                    (resp.error.empty() ? "" : (": " + resp.error));
        return res;
    }
    auto items = parseRssItems(resp.body, nowUnixSeconds());
    res.ok = true;
    res.itemCount = static_cast<int>(items.size());
    for (size_t i = 0; i < items.size() && i < 5; ++i) {
        res.sampleTitles.push_back(items[i].title);
    }
    return res;
}

}  // namespace quantariat
