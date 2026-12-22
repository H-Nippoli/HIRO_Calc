#pragma once

#include "battery_indicator.hpp"
#include "calculator_shell.hpp"
#include <algorithm>
#include <cstring>

namespace dentaku::ui {

struct LowBatteryUpdate {
    bool warningOpened = false;
    bool shutdownRequested = false;
    bool lockChanged = false;
};

// Caller persists locked() and routes power actions/input. Only fresh, trusted
// percentage samples can change protection state.
class LowBatteryProtection {
  public:
    void restore(bool persistentLock) {
        locked_ = persistentLock;
        warningActive_ = false;
        warningDismissed_ = false;
        shutdownIssued_ = false;
    }

    LowBatteryUpdate update(const BatteryIndicator &sample, bool fresh, bool usbPowered) {
        LowBatteryUpdate result;
        if (!fresh || !sample.enabled || !sample.available || !sample.present ||
            !sample.percentageValid || sample.percent > 100)
            return result;

        if (locked_) {
            if (usbPowered && sample.percent > 1) {
                locked_ = false;
                shutdownIssued_ = false;
                result.lockChanged = true;
            }
            return result;
        }

        if (sample.percent <= 1) {
            warningActive_ = false;
            warningDismissed_ = false;
            locked_ = true;
            result.lockChanged = true;
            if (!shutdownIssued_) {
                shutdownIssued_ = true;
                result.shutdownRequested = true;
            }
            return result;
        }

        if (sample.percent > 10) {
            warningActive_ = false;
            warningDismissed_ = false;
            return result;
        }
        if (!warningDismissed_ && !warningActive_) {
            warningActive_ = true;
            result.warningOpened = true;
        }
        return result;
    }

    bool warningActive() const {
        return warningActive_;
    }
    bool chargeOnly() const {
        return locked_;
    }
    bool locked() const {
        return locked_;
    }

    void acknowledgeWarning() {
        if (!warningActive_)
            return;
        warningActive_ = false;
        warningDismissed_ = true;
    }

    template <class Canvas> void paintWarning(Canvas &canvas, const CalculatorShell &shell) const {
        if (!warningActive_)
            return;
        const auto &g = shell.geometry;
        const auto colors = shell.colors();
        const int width = std::min(252, std::max(1, g.width - 24));
        const int height = 112;
        const int x = std::max(0, (g.width - width) / 2);
        const int y = std::max(0, (g.height - height) / 2);
        paintDialogPanel(canvas, {x, y, width, height}, colors);
        const char *title = "Low battery";
        const char *action = "EXE / tap: Continue";
        canvas.label(x + (width - int(std::strlen(title)) * 6) / 2, y + 17, title, colors.warning);
        canvas.label(x + (width - int(std::strlen(action)) * 6) / 2, y + 51, action, colors.accent);
        canvas.label(x + (width - 126) / 2, y + 78, "Shutdown at 1%", colors.muted);
    }

    template <class Canvas>
    void paintChargeOnly(Canvas &canvas, const CalculatorShell &shell) const {
        if (!locked_)
            return;
        const auto &g = shell.geometry;
        const auto colors = shell.colors();
        const char *title = "Please charge";
        const std::string level = shell.battery.percentageValid && shell.battery.percent <= 100
                                      ? "Battery: " + std::to_string(shell.battery.percent) + "%"
                                      : "Battery: unavailable";
        const char *hint = "Connect USB to charge";
        canvas.fillRect(0, 0, g.width, g.height, colors.background);
        canvas.label((g.width - int(std::strlen(title)) * 6) / 2, g.height / 2 - 30, title,
                     colors.warning);
        canvas.label((g.width - int(level.size()) * 6) / 2, g.height / 2, level.c_str(),
                     colors.text);
        canvas.label((g.width - int(std::strlen(hint)) * 6) / 2, g.height / 2 + 27, hint,
                     colors.muted);
    }

    bool warningConfirmHit(int x, int y, const CalculatorShell &shell) const {
        if (!warningActive_)
            return false;
        const auto &g = shell.geometry;
        const int width = std::min(252, std::max(1, g.width - 24));
        const int height = 112;
        const int left = std::max(0, (g.width - width) / 2);
        const int top = std::max(0, (g.height - height) / 2);
        return x >= left && x < left + width && y >= top && y < top + height;
    }

  private:
    bool locked_ = false;
    bool warningActive_ = false;
    bool warningDismissed_ = false;
    bool shutdownIssued_ = false;
};

} // namespace dentaku::ui
