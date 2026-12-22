#pragma once
#include "calculator_shell.hpp"
#include "control_style.hpp"
#include <array>
#include <cstdint>
#include <cstdio>
#include <string>

namespace dentaku::ui {
class ClockView {
  public:
    enum class Action { None, Save, Back };
    void open(std::array<int, 6> localDate, int offsetMinutes = 540, bool valid = false,
              bool present = true) {
        fields_ = {};
        editing_ = {};
        digitCount_ = {};
        offset_ = offsetMinutes;
        offsetEntrySign_ = 0;
        selected_ = 0;
        present_ = present;
        valid_ = valid;
        if (valid && present)
            for (std::size_t i = 0; i < 6; ++i)
                fields_[i] = localDate[i];
        else {
            fields_[0] = fields_[1] = fields_[2] = fields_[3] = fields_[4] = fields_[5] = -1;
        }
        for (std::size_t i = 0; i < 6; ++i)
            if (fields_[i] >= 0)
                digitCount_[i] = digits(fields_[i]);
        if (offset_)
            digitCount_[6] = digits(std::abs(offset_));
    }
    std::size_t selectedField() const {
        return selected_;
    }
    int field(std::size_t i) const {
        return fields_.at(i);
    }
    int offsetMinutes() const {
        return offset_;
    }
    bool value(int64_t &utc, int &offset, std::string &error) const {
        return validateValue(utc, offset, error, nullptr);
    }
    bool prepareSave(int64_t &utc, int &offset, std::string &error) {
        std::size_t invalid = selected_;
        if (validateValue(utc, offset, error, &invalid))
            return true;
        select(invalid);
        return false;
    }
    Action key(const std::string &key) {
        if (key == "LEFT" || key == "UP") {
            select((selected_ + 6) % 7);
            return Action::None;
        }
        if (key == "RIGHT" || key == "DOWN") {
            select((selected_ + 1) % 7);
            return Action::None;
        }
        if (key == "BACK" || key == "HOME")
            return Action::Back;
        if (key == "EXE" || key == "ENTER") {
            int64_t utc;
            int offset;
            std::string error;
            return prepareSave(utc, offset, error) ? Action::Save : Action::None;
        }
        if (key == "AC") {
            if (selected_ < 6)
                fields_[selected_] = -1;
            else {
                offset_ = 0;
                offsetEntrySign_ = 0;
            }
            editing_[selected_] = false;
            digitCount_[selected_] = 0;
            return Action::None;
        }
        if (key == "DEL" || key == "DELETE") {
            if (digitCount_[selected_]) {
                if (selected_ < 6) {
                    fields_[selected_] /= 10;
                    if (--digitCount_[selected_] == 0)
                        fields_[selected_] = -1;
                } else {
                    offset_ /= 10;
                    --digitCount_[selected_];
                }
            }
            editing_[selected_] = digitCount_[selected_] > 0;
            return Action::None;
        }
        if (key == "+" || key == "-") {
            int delta = key == "+" ? 1 : -1;
            if (selected_ < 6) {
                if (fields_[selected_] < 0)
                    fields_[selected_] = 0;
                fields_[selected_] += delta;
            } else {
                offset_ += delta;
                offsetEntrySign_ = delta;
            }
            editing_[selected_] = false;
            digitCount_[selected_] = 0;
            return Action::None;
        }
        if (key.size() == 1 && key[0] >= '0' && key[0] <= '9') {
            if (!editing_[selected_])
                digitCount_[selected_] = 0;
            const int digit = key[0] - '0';
            const unsigned maxDigits = selected_ == 0 ? 4 : selected_ == 6 ? 3 : 2;
            const int entrySign = offsetEntrySign_ ? offsetEntrySign_ : (offset_ < 0 ? -1 : 1);
            if (digitCount_[selected_] >= maxDigits) {
                digitCount_[selected_] = 0;
                if (selected_ < 6)
                    fields_[selected_] = -1;
                else
                    offset_ = 0;
            }
            if (selected_ < 6) {
                int v = editing_[selected_] && fields_[selected_] >= 0 ? fields_[selected_] : 0;
                fields_[selected_] = v * 10 + digit;
            } else {
                const int sign = entrySign;
                const int v = editing_[selected_] ? std::abs(offset_) : 0;
                offset_ = sign * (v * 10 + digit);
            }
            ++digitCount_[selected_];
            editing_[selected_] = true;
            return Action::None;
        }
        return Action::None;
    }
    Action touch(int x, int y, const ShellGeometry &g) {
        if (x < 0 || x >= g.width || y < g.top || y >= g.height - g.footer)
            return Action::None;
        if (backControl(g).contains(x, y))
            return Action::Back;
        const ControlRect save{g.width - 64, actionBarTop(g), 58, 22};
        if (save.contains(x, y)) {
            int64_t utc;
            int offset;
            std::string error;
            return prepareSave(utc, offset, error) ? Action::Save : Action::None;
        }
        const int rowTop = g.top + 32, rowH = 38;
        for (std::size_t i = 0; i < 7; ++i) {
            const int row = i < 3 ? 0 : i < 6 ? 1 : 2;
            const int col = row == 0 ? int(i) : row == 1 ? int(i - 3) : 0;
            const int columns = row == 0 ? 3 : row == 1 ? 3 : 1;
            const int cellW = (g.width - 24) / columns;
            const int left = 12 + col * cellW, top = rowTop + row * 40;
            if (x >= left && x < left + cellW - 4 && y >= top && y < top + rowH) {
                select(i);
                return Action::None;
            }
        }
        return Action::None;
    }
    template <class Canvas> void page(Canvas &c, const ShellGeometry &g, const Palette &p) const {
        c.label(12, g.top + 12, "RTC date and time", p.text);
        if (!valid_ || !present_)
            c.label(12, g.top + 22, "NOT SET", p.warning);
        const char *names[] = {"YEAR", "MONTH", "DAY", "HOUR", "MIN", "SEC", "UTC MIN"};
        for (std::size_t i = 0; i < 7; ++i) {
            const int row = i < 3 ? 0 : i < 6 ? 1 : 2;
            const int col = row == 0 ? int(i) : row == 1 ? int(i - 3) : 0;
            const int cols = row == 2 ? 1 : 3;
            const int cellW = (g.width - 24) / cols, left = 12 + col * cellW,
                      top = g.top + 32 + row * 40;
            char buf[12];
            if (i == 6)
                std::snprintf(buf, sizeof(buf), "%+d", offset_);
            else if (fields_[i] < 0)
                std::snprintf(buf, sizeof(buf), "--");
            else
                std::snprintf(buf, sizeof(buf), i == 0 ? "%04d" : "%02d", fields_[i]);
            c.fillRoundRect(left, top, cellW - 4, 38, 5, i == selected_ ? p.selection : p.panel);
            c.label(left + 5, top + 4, names[i], p.muted);
            c.label(left + 5, top + 19, buf, i == selected_ ? p.accent : p.text);
        }
        paintBackControl(c, g, p);
        paintButton(c, {g.width - 64, actionBarTop(g), 58, 22}, "SAVE", p, true, true);
    }

  private:
    std::array<int, 6> fields_{{-1, -1, -1, -1, -1, -1}};
    int offset_ = 540;
    std::size_t selected_ = 0;
    bool present_ = false, valid_ = false;
    std::array<bool, 7> editing_{};
    std::array<unsigned, 7> digitCount_{};
    int offsetEntrySign_ = 0;
    bool validateValue(int64_t &utc, int &offset, std::string &error, std::size_t *invalid) const {
        const auto reject = [&](std::size_t field, const char *message) {
            if (invalid)
                *invalid = field;
            error = message;
            return false;
        };
        const int y = fields_[0], m = fields_[1], d = fields_[2], hh = fields_[3], mm = fields_[4],
                  ss = fields_[5];
        if (y < 2000 || y > 2099)
            return reject(0, "YEAR: enter 2000-2099");
        if (m < 1 || m > 12)
            return reject(1, "MONTH: enter 1-12");
        if (d < 1 || d > daysInMonth(y, m))
            return reject(2, "DAY invalid for YEAR/MONTH");
        if (hh < 0 || hh > 23)
            return reject(3, "HOUR: enter 0-23");
        if (mm < 0 || mm > 59)
            return reject(4, "MINUTE: enter 0-59");
        if (ss < 0 || ss > 59)
            return reject(5, "SECOND: enter 0-59");
        if (offset_ < -840 || offset_ > 840)
            return reject(6, "UTC MIN: -840 to +840");
        const int64_t local =
            daysFromCivil(y, unsigned(m), unsigned(d)) * 86400 + hh * 3600 + mm * 60 + ss;
        const int64_t candidate = local - int64_t(offset_) * 60;
        if (candidate < 946684800LL || candidate > 4102444799LL)
            return reject(6, "UTC date must be 2000-2099");
        utc = candidate;
        offset = offset_;
        error.clear();
        return true;
    }
    static unsigned digits(int n) {
        unsigned count = 1;
        while (n >= 10) {
            n /= 10;
            ++count;
        }
        return count;
    }
    void select(std::size_t field) {
        selected_ = field;
        offsetEntrySign_ = 0;
        editing_[selected_] = false;
        digitCount_[selected_] = field < 6 ? (fields_[field] >= 0 ? digits(fields_[field]) : 0)
                                           : (offset_ ? digits(std::abs(offset_)) : 0);
    }
    static bool leap(int y) {
        return y % 4 == 0 && (y % 100 != 0 || y % 400 == 0);
    }
    static int daysInMonth(int y, int m) {
        static const int d[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
        return m == 2 && leap(y) ? 29 : d[m - 1];
    }
    static int64_t daysFromCivil(int y, unsigned m, unsigned d) {
        y -= m <= 2;
        const int era = (y >= 0 ? y : y - 399) / 400;
        const unsigned yo = unsigned(y - era * 400);
        const unsigned shifted = m > 2 ? m - 3 : m + 9;
        const unsigned doy = (153 * shifted + 2) / 5 + d - 1;
        return int64_t(era) * 146097 + int(yo * 365 + yo / 4 - yo / 100) + doy - 719468;
    }
};
}
