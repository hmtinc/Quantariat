#include "core/MarketHours.hpp"

#include <algorithm>
#include <cctype>
#include <ctime>
#include <iomanip>
#include <sstream>

namespace quantariat {
namespace {

std::string toUpper(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    return s;
}

bool isLeapYear(int y) {
    return (y % 4 == 0 && y % 100 != 0) || (y % 400 == 0);
}

int daysInMonth(int y, int m) {
    static const int kDays[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (m == 2 && isLeapYear(y)) return 29;
    return kDays[std::clamp(m, 1, 12) - 1];
}

// Day of week: 0=Sun .. 6=Sat (Sakamoto's algorithm).
int dayOfWeek(int y, int m, int d) {
    static const int t[12] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
    if (m < 3) y -= 1;
    return (y + y / 4 - y / 100 + y / 400 + t[m - 1] + d) % 7;
}

// Nth weekday (1..5) of a given month (targetWday: 0=Sun .. 6=Sat).
int nthWeekdayOfMonth(int y, int m, int targetWday, int n) {
    int firstWday = dayOfWeek(y, m, 1);
    int offset = (targetWday - firstWday + 7) % 7;
    return 1 + offset + (n - 1) * 7;
}

int lastWeekdayOfMonth(int y, int m, int targetWday) {
    int dim = daysInMonth(y, m);
    int lastWday = dayOfWeek(y, m, dim);
    int diff = (lastWday - targetWday + 7) % 7;
    return dim - diff;
}

// Anonymous Gregorian algorithm for Easter Sunday.
void easterSunday(int y, int& outMonth, int& outDay) {
    int a = y % 19;
    int b = y / 100;
    int c = y % 100;
    int d = b / 4;
    int e = b % 4;
    int f = (b + 8) / 25;
    int g = (b - f + 1) / 3;
    int h = (19 * a + b - d - g + 15) % 30;
    int i = c / 4;
    int k = c % 4;
    int l = (32 + 2 * e + 2 * i - h - k) % 7;
    int m = (a + 11 * h + 22 * l) / 451;
    outMonth = (h + l - 7 * m + 114) / 31;
    outDay = ((h + l - 7 * m + 114) % 31) + 1;
}

// Shift UTC civil date/time by fixed hour offset (negative for EST/EDT).
EasternTime utcWithOffset(int64_t unixSeconds, int offsetHours, bool isDst) {
    int64_t shifted = unixSeconds + static_cast<int64_t>(offsetHours) * 3600;
    std::time_t tt = static_cast<std::time_t>(shifted);
    std::tm tm{};
#if defined(_WIN32)
    gmtime_s(&tm, &tt);
#else
    gmtime_r(&tt, &tm);
#endif
    EasternTime et;
    et.year = tm.tm_year + 1900;
    et.month = tm.tm_mon + 1;
    et.day = tm.tm_mday;
    et.weekday = tm.tm_wday;
    et.hour = tm.tm_hour;
    et.minute = tm.tm_min;
    et.isDst = isDst;
    return et;
}

// Check whether a UTC unix timestamp falls within US Eastern Daylight Time (EDT = UTC-4).
// DST starts 2nd Sunday in March at 02:00 EST (07:00 UTC),
// ends 1st Sunday in November at 02:00 EDT (06:00 UTC).
bool isUsEasternDst(int64_t unixSeconds) {
    EasternTime utc = utcWithOffset(unixSeconds, 0, false);
    if (utc.month < 3 || utc.month > 11) return false;
    if (utc.month > 3 && utc.month < 11) return true;
    if (utc.month == 3) {
        int startDay = nthWeekdayOfMonth(utc.year, 3, 0, 2);
        if (utc.day < startDay) return false;
        if (utc.day > startDay) return true;
        return utc.hour >= 7;  // 02:00 EST == 07:00 UTC
    }
    // November
    int endDay = nthWeekdayOfMonth(utc.year, 11, 0, 1);
    if (utc.day < endDay) return true;
    if (utc.day > endDay) return false;
    return utc.hour < 6;  // 02:00 EDT == 06:00 UTC
}

bool isObservedFixedHoliday(int y, int m, int d, int targetMonth, int targetDay) {
    if (m == targetMonth && d == targetDay) {
        int wd = dayOfWeek(y, m, d);
        return wd >= 1 && wd <= 5;
    }
    // If holiday falls on Saturday, observed on preceding Friday.
    int hWd = dayOfWeek(y, targetMonth, targetDay);
    if (hWd == 6) {
        if (targetDay > 1) {
            return m == targetMonth && d == targetDay - 1;
        }
        // Jan 1 on Saturday -> Dec 31 of prior year
        int prevMonth = (targetMonth == 1) ? 12 : targetMonth - 1;
        int prevYear = (targetMonth == 1) ? y - 1 : y;
        return m == prevMonth && d == daysInMonth(prevYear, prevMonth);
    }
    // If holiday falls on Sunday, observed on following Monday.
    if (hWd == 0) {
        return m == targetMonth && d == targetDay + 1;
    }
    return false;
}

}  // namespace

std::string MarketHours::normalizeExchange(const std::string& ticker,
                                           const std::string& exchange) {
    std::string upTicker = toUpper(ticker);
    std::string upEx = toUpper(exchange);
    if (upTicker.size() > 3 && upTicker.substr(upTicker.size() - 3) == ".TO") {
        return "TSX";
    }
    if (upEx.find("TSX") != std::string::npos || upEx == "TOR") {
        return "TSX";
    }
    if (upEx.find("NASDAQ") != std::string::npos || upEx == "NMS" || upEx == "NGM" || upEx == "NCM") {
        return "NASDAQ";
    }
    if (upEx.find("NYSE") != std::string::npos || upEx == "NYQ" || upEx == "ASE" || upEx == "PCX") {
        return "NYSE";
    }
    return "NYSE";
}

EasternTime MarketHours::toEasternTime(int64_t unixSeconds) {
    bool dst = isUsEasternDst(unixSeconds);
    return utcWithOffset(unixSeconds, dst ? -4 : -5, dst);
}

std::string MarketHours::formatEasternTime(int64_t unixSeconds) {
    static const char* kDays[7] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
    EasternTime et = toEasternTime(unixSeconds);
    std::ostringstream oss;
    oss << kDays[std::clamp(et.weekday, 0, 6)] << " "
        << et.year << "-"
        << std::setw(2) << std::setfill('0') << et.month << "-"
        << std::setw(2) << std::setfill('0') << et.day << " "
        << std::setw(2) << std::setfill('0') << et.hour << ":"
        << std::setw(2) << std::setfill('0') << et.minute << " "
        << (et.isDst ? "EDT" : "EST");
    return oss.str();
}

bool MarketHours::isMarketHoliday(const std::string& exchange, int year, int month, int day) {
    const std::string ex = toUpper(exchange);

    // Good Friday (Easter Sunday minus 2 days) — both US and Canada.
    int eMonth = 0, eDay = 0;
    easterSunday(year, eMonth, eDay);
    int gfMonth = eMonth;
    int gfDay = eDay - 2;
    if (gfDay <= 0) {
        gfMonth -= 1;
        gfDay += daysInMonth(year, gfMonth);
    }
    if (month == gfMonth && day == gfDay) return true;

    // Shared New Year's Day and Christmas Day (observed).
    if (isObservedFixedHoliday(year, month, day, 1, 1)) return true;
    if (isObservedFixedHoliday(year, month, day, 12, 25)) return true;
    // Also handle Dec 31 observed when next year's Jan 1 is Saturday.
    if (month == 12 && day == 31 && dayOfWeek(year + 1, 1, 1) == 6) return true;

    if (ex == "TSX") {
        // Family Day: 3rd Monday in February
        if (month == 2 && day == nthWeekdayOfMonth(year, 2, 1, 3)) return true;
        // Victoria Day: Monday strictly before May 25
        if (month == 5 && dayOfWeek(year, 5, day) == 1 && day >= 18 && day <= 24) return true;
        // Canada Day: July 1 (observed)
        if (isObservedFixedHoliday(year, month, day, 7, 1)) return true;
        // Civic Holiday: 1st Monday in August
        if (month == 8 && day == nthWeekdayOfMonth(year, 8, 1, 1)) return true;
        // Labour Day: 1st Monday in September
        if (month == 9 && day == nthWeekdayOfMonth(year, 9, 1, 1)) return true;
        // Canadian Thanksgiving: 2nd Monday in October
        if (month == 10 && day == nthWeekdayOfMonth(year, 10, 1, 2)) return true;
        // Boxing Day: Dec 26 (if Sat/Sun/Mon shift appropriately to next weekday)
        if (month == 12) {
            int wd25 = dayOfWeek(year, 12, 25);
            int boxingObs = 26;
            if (wd25 == 5) boxingObs = 28;       // Xmas Fri, Boxing Sat -> Mon 28
            else if (wd25 == 6) boxingObs = 28;  // Xmas Sat (obs Mon 27), Boxing Sun -> Tue 28
            else if (wd25 == 0) boxingObs = 27;  // Xmas Sun (obs Mon 26), Boxing Mon -> Tue 27
            if (day == boxingObs) return true;
        }
        return false;
    }

    // US equities (NYSE / NASDAQ)
    if (month == 1 && day == nthWeekdayOfMonth(year, 1, 1, 3)) return true;  // MLK Day
    if (month == 2 && day == nthWeekdayOfMonth(year, 2, 1, 3)) return true;  // Presidents' Day
    if (month == 5 && day == lastWeekdayOfMonth(year, 5, 1)) return true;    // Memorial Day
    if (isObservedFixedHoliday(year, month, day, 6, 19)) return true;        // Juneteenth
    if (isObservedFixedHoliday(year, month, day, 7, 4)) return true;         // Independence Day
    if (month == 9 && day == nthWeekdayOfMonth(year, 9, 1, 1)) return true;  // Labor Day
    if (month == 11 && day == nthWeekdayOfMonth(year, 11, 4, 4)) return true; // Thanksgiving
    return false;
}

std::string MarketHours::toString(MarketSession session) {
    switch (session) {
        case MarketSession::Regular:
            return "REGULAR";
        case MarketSession::Extended23x5:
            return "EXTENDED_23_5";
        case MarketSession::Closed:
        default:
            return "CLOSED";
    }
}

MarketStatus MarketHours::statusForExchange(const std::string& exchange, int64_t unixSeconds) {
    const std::string ex = normalizeExchange("", exchange);
    const EasternTime et = toEasternTime(unixSeconds);
    const int mins = et.hour * 60 + et.minute;
    const bool isWeekday = (et.weekday >= 1 && et.weekday <= 5);
    const bool isHoliday = isWeekday && isMarketHoliday(ex, et.year, et.month, et.day);

    MarketStatus out;
    out.exchange = ex;

    if (isHoliday) {
        out.session = MarketSession::Closed;
        out.sessionLabel = toString(out.session);
        out.isOpen = false;
        out.isRegular = false;
        out.detail = "Market closed (holiday)";
        return out;
    }

    // Regular hours for NYSE, NASDAQ, TSX: Mon-Fri 09:30 - 16:00 ET
    if (isWeekday && mins >= 9 * 60 + 30 && mins < 16 * 60) {
        out.session = MarketSession::Regular;
        out.sessionLabel = toString(out.session);
        out.isOpen = true;
        out.isRegular = true;
        out.detail = "Regular hours (09:30-16:00 ET)";
        return out;
    }

    // NASDAQ 23/5 extended session:
    // Sun 20:00 ET -> Fri 20:00 ET, with daily 20:00-21:00 ET maintenance break.
    if (ex == "NASDAQ") {
        const bool in23x5 =
            (et.weekday == 0 && mins >= 20 * 60) ||
            (et.weekday >= 1 && et.weekday <= 4 && (mins < 20 * 60 || mins >= 21 * 60)) ||
            (et.weekday == 5 && mins < 20 * 60);
        if (in23x5) {
            out.session = MarketSession::Extended23x5;
            out.sessionLabel = toString(out.session);
            out.isOpen = true;
            out.isRegular = false;
            out.detail = "NASDAQ 23/5 extended session (wider spreads / thinner liquidity)";
            return out;
        }
        out.session = MarketSession::Closed;
        out.sessionLabel = toString(out.session);
        out.isOpen = false;
        out.isRegular = false;
        out.detail = (et.weekday == 6 || (et.weekday == 0 && mins < 20 * 60) || (et.weekday == 5 && mins >= 20 * 60))
                         ? "Market closed (weekend)"
                         : "NASDAQ 23/5 daily break (20:00-21:00 ET)";
        return out;
    }

    // NYSE and TSX: 09:30-16:00 ET Mon-Fri only
    out.session = MarketSession::Closed;
    out.sessionLabel = toString(out.session);
    out.isOpen = false;
    out.isRegular = false;
    out.detail = isWeekday ? "Market closed (outside 09:30-16:00 ET)" : "Market closed (weekend)";
    return out;
}

MarketStatus MarketHours::status(const std::string& ticker,
                                 const std::string& exchange,
                                 int64_t unixSeconds) {
    return statusForExchange(normalizeExchange(ticker, exchange), unixSeconds);
}

std::vector<MarketStatus> MarketHours::allExchangeStatuses(int64_t unixSeconds) {
    return {
        statusForExchange("NASDAQ", unixSeconds),
        statusForExchange("NYSE", unixSeconds),
        statusForExchange("TSX", unixSeconds)
    };
}

bool MarketHours::isOffHours(int64_t unixSeconds) {
    for (const auto& s : allExchangeStatuses(unixSeconds)) {
        if (s.isRegular) return false;
    }
    return true;
}

}  // namespace quantariat
