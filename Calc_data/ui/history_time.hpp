#pragma once
#include <cstdint>
#include <cstdio>
#include <string>

namespace dentaku::ui {
// Return an empty string for old entries or dates outside the supported RTC era.
inline std::string historyTimestamp(int64_t utcSeconds, int16_t offsetMinutes) {
    if (utcSeconds == 0 || offsetMinutes < -14 * 60 || offsetMinutes > 14 * 60 ||
        utcSeconds < 946634400LL || utcSeconds > 4102495200LL)
        return {};
    const int64_t local = utcSeconds + int64_t(offsetMinutes) * 60;
    int64_t days = local / 86400, seconds = local % 86400;
    if (seconds < 0) {
        seconds += 86400;
        --days;
    }
    // Gregorian civil date conversion, with day zero at 1970-01-01.
    days += 719468;
    const int64_t era = (days >= 0 ? days : days - 146096) / 146097;
    const unsigned doe = unsigned(days - era * 146097);
    const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int year = int(yoe) + int(era * 400);
    const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const unsigned mp = (5 * doy + 2) / 153;
    const unsigned day = doy - (153 * mp + 2) / 5 + 1;
    const unsigned month = mp + (mp < 10 ? 3 : -9);
    year += month <= 2;
    if (year < 2000 || year > 2099)
        return {};
    char out[24];
    std::snprintf(out, sizeof(out), "%04d-%02u-%02u %02lld:%02lld:%02lld", year, month, day,
                  static_cast<long long>(seconds / 3600),
                  static_cast<long long>((seconds % 3600) / 60),
                  static_cast<long long>(seconds % 60));
    return out;
}
}
