#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace quantariat {

enum class MarketSession {
    Regular,
    Extended23x5,
    Closed
};

struct MarketStatus {
    std::string exchange;      // "NYSE" | "NASDAQ" | "TSX"
    MarketSession session = MarketSession::Closed;
    std::string sessionLabel;  // "REGULAR" | "EXTENDED_23_5" | "CLOSED"
    bool isOpen = false;
    bool isRegular = false;
    std::string detail;
};

struct EasternTime {
    int year = 1970;
    int month = 1;    // 1..12
    int day = 1;      // 1..31
    int weekday = 0;  // 0=Sun .. 6=Sat
    int hour = 0;     // 0..23
    int minute = 0;   // 0..59
    bool isDst = false;
};

class MarketHours {
public:
    static std::string normalizeExchange(const std::string& ticker,
                                         const std::string& exchange = "");

    static EasternTime toEasternTime(int64_t unixSeconds);
    static std::string formatEasternTime(int64_t unixSeconds);

    static bool isMarketHoliday(const std::string& exchange, int year, int month, int day);

    static MarketStatus statusForExchange(const std::string& exchange, int64_t unixSeconds);
    static MarketStatus status(const std::string& ticker,
                               const std::string& exchange,
                               int64_t unixSeconds);

    static std::vector<MarketStatus> allExchangeStatuses(int64_t unixSeconds);
    static bool isOffHours(int64_t unixSeconds);
    static std::string toString(MarketSession session);
};

}  // namespace quantariat
