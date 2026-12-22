#pragma once

#include <cstdint>

namespace dentaku::rtc {

// RX8900SA/CE driver. Values passed to/from this API are UTC seconds since
// 1970-01-01; the chip's two-digit year field is deliberately limited to 2000-2099.
template <class Bus> class Rx8900 {
  public:
    static constexpr std::uint8_t address = 0x32;
    explicit Rx8900(Bus &bus) : bus_(bus) {}

    // Probe and read status only. A cold initialization uses the RX8900's
    // non-rechargeable-cell profile from Epson Figure 25.
    bool begin() {
        std::uint8_t status = 0;
        return bus_.read(0x0e, status);
    }

    bool readUtc(std::int64_t &seconds) {
        std::uint8_t flags = 0, raw[7]{};
        if (!bus_.read(0x0e, flags) || (flags & 0x02u))
            return false; // VLF
        if (!bus_.readBlock(0x00, raw, 7))
            return false;
        DateTime dt{};
        if (!decode(raw, dt))
            return false;
        const std::int64_t first = toEpoch(dt);
        // Calendar and time registers are held coherent across each I2C read,
        // but this second snapshot catches a rollover between flag and burst.
        std::uint8_t again = 0;
        if (!bus_.readBlock(0x00, raw, 7) || !decode(raw, dt))
            return false;
        const std::int64_t candidate = toEpoch(dt);
        if (candidate < first || candidate - first > 2)
            return false;
        if (!bus_.read(0x0e, again) || (again & 0x02u))
            return false;
        seconds = candidate;
        return true;
    }

    // Caller must wait at least 3 s after initial RTC power-up before setting
    // the calendar, as required by Epson §8.11.
    bool setUtc(std::int64_t seconds) {
        DateTime dt{};
        if (!fromEpoch(seconds, dt))
            return false;
        std::uint8_t flags = 0;
        if (!bus_.read(0x0e, flags))
            return false;
        std::uint8_t raw[7]{
            bcd(dt.second),    bcd(dt.minute),
            bcd(dt.hour),      std::uint8_t(1u << weekday(dt.year, dt.month, dt.day)),
            bcd(dt.day),       bcd(dt.month),
            bcd(dt.year % 100)};
        return (flags & 0x02u) ? initializeCold(seconds, raw) : setHealthy(seconds, raw);
    }

    struct DateTime {
        int year = 2000, month = 1, day = 1, hour = 0, minute = 0, second = 0;
    };
    static bool leap(int y) {
        return y % 4 == 0;
    }
    static bool fromEpoch(std::int64_t t, DateTime &d) {
        constexpr std::int64_t min = 946684800LL, max = 4102444799LL;
        if (t < min || t > max)
            return false;
        std::int64_t days = t / 86400, rem = t % 86400;
        int y = 1970;
        while (days >= (leap(y) ? 366 : 365)) {
            days -= leap(y) ? 366 : 365;
            ++y;
        }
        int m = 1;
        while (days >= monthDays(y, m)) {
            days -= monthDays(y, m);
            ++m;
        }
        d = {y, m, int(days) + 1, int(rem / 3600), int(rem / 60 % 60), int(rem % 60)};
        return true;
    }
    static std::int64_t toEpoch(const DateTime &d) {
        std::int64_t days = 0;
        for (int y = 1970; y < d.year; ++y)
            days += leap(y) ? 366 : 365;
        for (int m = 1; m < d.month; ++m)
            days += monthDays(d.year, m);
        days += d.day - 1;
        return days * 86400 + d.hour * 3600 + d.minute * 60 + d.second;
    }

  private:
    Bus &bus_;
    static bool closeTo(std::int64_t actual, std::int64_t expected) {
        return actual >= expected && actual <= expected + 2;
    }
    bool readRawTime(std::int64_t &value) {
        std::uint8_t raw[7]{};
        DateTime dt{};
        if (!bus_.readBlock(0x00, raw, 7) || !decode(raw, dt))
            return false;
        value = toEpoch(dt);
        return true;
    }
    bool initializeCold(std::int64_t expected, const std::uint8_t *time) {
        std::uint8_t status = 0;
        // Epson §8.12 baseline: interrupts/timers disabled, TEST=0, and
        // CSEL=01 (2 s compensation). Figure 25 is the non-rechargeable-cell
        // profile: 18h=00h (VDETOFF=0, SWOFF=0, BKSMP=00).
        if (!bus_.write(0x0f, 0x40))
            return false;
        std::uint8_t zero[6]{}; // 07h RAM, alarms 08h-0Ah, timer 0Bh-0Ch
        if (!bus_.writeBlock(0x07, zero, 6) || !bus_.write(0x0d, 0x00) || !bus_.write(0x18, 0x00))
            return false;
        std::uint8_t ctrl = 0, ext = 0, backup = 0, checks[6]{};
        if (!bus_.read(0x0f, ctrl) || ctrl != 0x40 || !bus_.read(0x0d, ext) || ext != 0 ||
            !bus_.read(0x18, backup) || backup != 0 || !bus_.readBlock(0x07, checks, 6))
            return false;
        for (auto v : checks)
            if (v != 0)
                return false;
        // Clear VDET and interrupt flags while writing 1 to VLF (write-1 is
        // ignored), so a previously set VLF remains set until everything else
        // has been initialized and verified.
        if (!bus_.write(0x0e, 0x02))
            return false;
        // UF/TF/AF may legitimately reassert as events occur while the
        // initialization sequence is running. VLF must remain set until the
        // final clear, and a newly detected VDET still invalidates the setup.
        if (!bus_.read(0x0e, status) || (status & 0x03u) != 0x02u)
            return false;
        // RESET is momentary at STOP; then write the complete calendar block.
        if (!bus_.write(0x0f, 0x41) || !bus_.writeBlock(0x00, time, 7))
            return false;
        if (!bus_.read(0x0f, ctrl) || ctrl != 0x40)
            return false;
        std::int64_t actual = 0;
        if (!readRawTime(actual) || !closeTo(actual, expected))
            return false;
        // Verify the profile again immediately before clearing VLF.
        if (!bus_.read(0x0d, ext) || ext != 0 || !bus_.read(0x18, backup) || backup != 0 ||
            !bus_.readBlock(0x07, checks, 6))
            return false;
        for (auto v : checks)
            if (v != 0)
                return false;
        if (!bus_.read(0x0e, status) || (status & 0x02u) == 0)
            return false;
        if (!bus_.write(0x0e, 0x00))
            return false;
        if (!bus_.read(0x0e, status) || (status & 0x03u) != 0)
            return false;
        return readRawTime(actual) && closeTo(actual, expected);
    }
    bool setHealthy(std::int64_t expected, const std::uint8_t *time) {
        std::uint8_t control = 0, verify = 0, flags = 0;
        if (!bus_.read(0x0f, control) || !bus_.write(0x0f, std::uint8_t(control | 0x01u)) ||
            !bus_.writeBlock(0x00, time, 7) || !bus_.read(0x0f, verify) || (verify & 0x01u) ||
            (verify & 0xfeu) != (control & 0xfeu) || !bus_.read(0x0e, flags) || (flags & 0x02u))
            return false;
        std::int64_t actual = 0;
        return readRawTime(actual) && closeTo(actual, expected);
    }
    static int monthDays(int y, int m) {
        static constexpr int n[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
        return n[m - 1] + (m == 2 && leap(y));
    }
    static std::uint8_t bcd(int v) {
        return std::uint8_t((v / 10) * 16 + v % 10);
    }
    static bool unbcd(std::uint8_t v, int max, int &out) {
        int a = v & 15, b = (v >> 4) & 15;
        if (a > 9 || b > 9)
            return false;
        out = b * 10 + a;
        return out <= max;
    }
    static int weekday(int y, int m, int d) { // 0=Sunday
        static constexpr int offsets[] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
        if (m < 3)
            --y;
        return (y + y / 4 - y / 100 + y / 400 + offsets[m - 1] + d) % 7;
    }
    static bool decode(const std::uint8_t *r, DateTime &d) {
        int week = 0;
        if (!unbcd(r[0] & 0x7f, 59, d.second) || !unbcd(r[1] & 0x7f, 59, d.minute) ||
            !unbcd(r[2] & 0x3f, 23, d.hour) || !unbcd(r[4] & 0x3f, 31, d.day) ||
            !unbcd(r[5] & 0x1f, 12, d.month) || !unbcd(r[6], 99, week))
            return false;
        d.year = 2000 + week;
        if ((r[3] & 0x7f) == 0 || ((r[3] & 0x7f) & ((r[3] & 0x7f) - 1)) != 0)
            return false;
        return d.month >= 1 && d.day >= 1 && d.day <= monthDays(d.year, d.month);
    }
};
}
