#pragma once

#include "calculator_shell.hpp"
#include <algorithm>
#include <cstring>

namespace dentaku::ui {

// UI-only confirmation state. The caller owns input routing and power actions.
class ShutdownConfirmation {
  public:
    bool active = false;

    void request() {
        active = true;
    }
    void cancel() {
        active = false;
    }
    bool confirm() {
        if (!active)
            return false;
        active = false;
        return true;
    }

    template <class Canvas>
    void paint(Canvas &canvas, const CalculatorShell &shell, bool usbPowered = false) const {
        if (!active)
            return;
        const auto &g = shell.geometry;
        const auto colors = shell.colors();

        const int width = std::min(252, std::max(1, g.width - 24));
        const int height = usbPowered ? 128 : 104;
        const int x = std::max(0, (g.width - width) / 2);
        const int y = std::max(0, (g.height - height) / 2);
        paintDialogPanel(canvas, {x, y, width, height}, colors);

        canvas.label(x + (width - 60) / 2, y + 13, "Power off?", colors.text);
        const char *action = usbPowered ? "EXE: Confirm power off" : "EXE: Enter Ship mode";
        canvas.label(x + (width - int(std::strlen(action)) * 6) / 2, y + 39, action, colors.accent);
        if (usbPowered) {
            const char *hint = "Unplug USB to enter Ship";
            canvas.label(x + (width - int(std::strlen(hint)) * 6) / 2, y + 63, hint, colors.muted);
        }
        canvas.label(x + (width - 102) / 2, y + (usbPowered ? 95 : 67), "BACK / AC: Cancel",
                     colors.muted);
    }
};

} // namespace dentaku::ui
