#include "core/MarketHours.hpp"

#include <cassert>
#include <ctime>
#include <iostream>

namespace {

int64_t makeUtc(int year, int month, int day, int hour, int minute) {
    std::tm tm{};
    tm.tm_year = year - 1900;
    tm.tm_mon = month - 1;
    tm.tm_mday = day;
    tm.tm_hour = hour;
    tm.tm_min = minute;
    tm.tm_sec = 0;
#if defined(_WIN32)
    return static_cast<int64_t>(_mkgmtime(&tm));
#else
    return static_cast<int64_t>(timegm(&tm));
#endif
}

void testEasternDstConversion() {
    // Winter EST (UTC-5): 2026-12-28 03:58 UTC == Sun 2026-12-27 22:58 EST
    auto etWinter = quantariat::MarketHours::toEasternTime(makeUtc(2026, 12, 28, 3, 58));
    assert(etWinter.year == 2026 && etWinter.month == 12 && etWinter.day == 27);
    assert(etWinter.weekday == 0 && etWinter.hour == 22 && etWinter.minute == 58);
    assert(!etWinter.isDst);

    // Summer EDT (UTC-4): 2026-07-08 14:30 UTC == Wed 2026-07-08 10:30 EDT
    auto etSummer = quantariat::MarketHours::toEasternTime(makeUtc(2026, 7, 8, 14, 30));
    assert(etSummer.year == 2026 && etSummer.month == 7 && etSummer.day == 8);
    assert(etSummer.weekday == 3 && etSummer.hour == 10 && etSummer.minute == 30);
    assert(etSummer.isDst);
}

void testNormalizeExchange() {
    assert(quantariat::MarketHours::normalizeExchange("SHOP.TO", "") == "TSX");
    assert(quantariat::MarketHours::normalizeExchange("NVDA", "NASDAQ") == "NASDAQ");
    assert(quantariat::MarketHours::normalizeExchange("NVDA", "NMS") == "NASDAQ");
    assert(quantariat::MarketHours::normalizeExchange("JPM", "NYSE") == "NYSE");
    assert(quantariat::MarketHours::normalizeExchange("RY.TO", "NASDAQ") == "TSX");
}

void testSundayNight23x5() {
    // Sun 2026-12-27 22:58 EST (2026-12-28 03:58 UTC)
    int64_t ts = makeUtc(2026, 12, 28, 3, 58);
    auto nasdaq = quantariat::MarketHours::status("NVDA", "NASDAQ", ts);
    assert(nasdaq.session == quantariat::MarketSession::Extended23x5);
    assert(nasdaq.isOpen);
    assert(!nasdaq.isRegular);

    auto nyse = quantariat::MarketHours::status("JPM", "NYSE", ts);
    assert(nyse.session == quantariat::MarketSession::Closed);
    assert(!nyse.isOpen);

    auto tsx = quantariat::MarketHours::status("SHOP.TO", "TSX", ts);
    assert(tsx.session == quantariat::MarketSession::Closed);
    assert(!tsx.isOpen);

    // Off-hours because no exchange is in REGULAR 09:30-16:00 ET
    assert(quantariat::MarketHours::isOffHours(ts));
}

void testRegularHoursAndDailyBreak() {
    // Wed 2026-07-08 10:30 EDT (14:30 UTC) — all 3 open regular
    int64_t reg = makeUtc(2026, 7, 8, 14, 30);
    assert(quantariat::MarketHours::status("NVDA", "NASDAQ", reg).isRegular);
    assert(quantariat::MarketHours::status("JPM", "NYSE", reg).isRegular);
    assert(quantariat::MarketHours::status("SHOP.TO", "TSX", reg).isRegular);
    assert(!quantariat::MarketHours::isOffHours(reg));

    // Wed 2026-07-08 20:30 EDT (Thu 00:30 UTC) — NASDAQ daily maintenance break
    int64_t brk = makeUtc(2026, 7, 9, 0, 30);
    auto nBrk = quantariat::MarketHours::status("NVDA", "NASDAQ", brk);
    assert(!nBrk.isOpen);
    assert(nBrk.session == quantariat::MarketSession::Closed);

    // Wed 2026-07-08 21:15 EDT (Thu 01:15 UTC) — NASDAQ resumes 23/5, NYSE/TSX still closed
    int64_t after = makeUtc(2026, 7, 9, 1, 15);
    assert(quantariat::MarketHours::status("NVDA", "NASDAQ", after).session ==
           quantariat::MarketSession::Extended23x5);
    assert(!quantariat::MarketHours::status("JPM", "NYSE", after).isOpen);
    assert(!quantariat::MarketHours::status("SHOP.TO", "TSX", after).isOpen);
}

void testHolidays() {
    // 2026-12-25 (Fri): Christmas Day closed for all 3
    int64_t xmas = makeUtc(2026, 12, 25, 16, 0);
    assert(!quantariat::MarketHours::status("NVDA", "NASDAQ", xmas).isOpen);
    assert(!quantariat::MarketHours::status("JPM", "NYSE", xmas).isOpen);
    assert(!quantariat::MarketHours::status("SHOP.TO", "TSX", xmas).isOpen);

    // 2026-12-28 (Mon): Boxing Day observed -> TSX closed, US open regular
    int64_t boxing = makeUtc(2026, 12, 28, 16, 0);
    assert(quantariat::MarketHours::status("NVDA", "NASDAQ", boxing).isRegular);
    assert(quantariat::MarketHours::status("JPM", "NYSE", boxing).isRegular);
    assert(!quantariat::MarketHours::status("SHOP.TO", "TSX", boxing).isOpen);

    // 2026-07-01 (Wed): Canada Day -> TSX closed, US open regular
    int64_t canDay = makeUtc(2026, 7, 1, 15, 0);
    assert(quantariat::MarketHours::status("NVDA", "NASDAQ", canDay).isRegular);
    assert(!quantariat::MarketHours::status("SHOP.TO", "TSX", canDay).isOpen);
}

void testSaturdayClosed() {
    // Sat 2026-07-11 12:00 EDT (16:00 UTC)
    int64_t sat = makeUtc(2026, 7, 11, 16, 0);
    for (const auto& s : quantariat::MarketHours::allExchangeStatuses(sat)) {
        assert(!s.isOpen);
        assert(s.session == quantariat::MarketSession::Closed);
    }
}

}  // namespace

int main() {
    testEasternDstConversion();
    testNormalizeExchange();
    testSundayNight23x5();
    testRegularHoursAndDailyBreak();
    testHolidays();
    testSaturdayClosed();
    std::cout << "market_hours_unit_tests: ALL PASSED\n";
    return 0;
}
