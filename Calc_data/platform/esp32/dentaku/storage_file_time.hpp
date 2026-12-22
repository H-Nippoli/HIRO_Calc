#pragma once

#include "ui/history_time.hpp"
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <string>

namespace dentaku::storage {

struct FileTime {
    std::int64_t utc = 0;
    std::int16_t offsetMinutes = 0;
    std::string local;

    static FileTime fromRtc(std::int64_t seconds, int offset) {
        FileTime result;
        if (seconds < 946684800LL || seconds > 4102444799LL || offset < -840 || offset > 840)
            return result;
        result.local = dentaku::ui::historyTimestamp(seconds, std::int16_t(offset));
        if (!result.local.empty()) {
            result.utc = seconds;
            result.offsetMinutes = std::int16_t(offset);
        }
        return result;
    }
    bool valid() const {
        return !local.empty();
    }
    std::string day() const {
        return valid() ? local.substr(0, 10) : "undated";
    }
    std::string filenameTime() const {
        if (!valid())
            return {};
        std::string value;
        for (char c : local)
            if (c >= '0' && c <= '9')
                value += c;
        value.insert(8, "-");
        return value;
    }

    // FatFs VFS converts utime's value through localtime_r(). Project the RTC's
    // selected wall time into that timezone without changing TZ or system time.
    // Unknown dates use an explicit FAT sentinel, never a build/startup date.
    bool fatVfsTime(std::time_t &value) const {
        const auto wall = valid() ? local : std::string("1980-01-01 00:00:00");
        std::tm wanted{};
        int year = 0, month = 0;
        if (std::sscanf(wall.c_str(), "%d-%d-%d %d:%d:%d", &year, &month, &wanted.tm_mday,
                        &wanted.tm_hour, &wanted.tm_min, &wanted.tm_sec) != 6)
            return false;
        wanted.tm_year = year - 1900;
        wanted.tm_mon = month - 1;
        wanted.tm_sec &= ~1; // FAT modification timestamps have two-second resolution.
        wanted.tm_isdst = -1;
        auto working = wanted;
        value = std::mktime(&working);
        std::tm actual{};
        return value != std::time_t(-1) && localtime_r(&value, &actual) &&
               actual.tm_year == wanted.tm_year && actual.tm_mon == wanted.tm_mon &&
               actual.tm_mday == wanted.tm_mday && actual.tm_hour == wanted.tm_hour &&
               actual.tm_min == wanted.tm_min && actual.tm_sec == wanted.tm_sec;
    }
};

} // namespace dentaku::storage
