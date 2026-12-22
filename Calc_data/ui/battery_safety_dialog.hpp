#pragma once
#include "calculator_shell.hpp"
#include <algorithm>
#include <cstring>
namespace dentaku::ui {
inline unsigned batterySafetyTouchAction(int px, int py, const CalculatorShell &s) {
    const int w = std::min(284, s.geometry.width - 16), h = 142;
    const int x = (s.geometry.width - w) / 2, y = (s.geometry.height - h) / 2;
    if (px < x || px >= x + w)
        return 0;
    if (py >= y + 53 && py < y + 78)
        return 1;
    if (py >= y + 79 && py < y + 105)
        return 2;
    return 0;
}
template <class Canvas>
void paintBatterySafety(Canvas &c, const CalculatorShell &s, bool shutdown, bool healthy,
                        const char *reason = "Battery safety lock") {
    const auto p = s.colors();
    const int w = std::min(284, s.geometry.width - 16), h = 142;
    const int x = (s.geometry.width - w) / 2, y = (s.geometry.height - h) / 2;
    paintDialogPanel(c, {x, y, w, h}, p, true);
    const auto line = [&](int dy, const char *text, std::uint16_t color) {
        c.label(x + (w - int(std::strlen(text)) * 6) / 2, y + dy, text, color);
    };
    line(12, reason, p.danger);
    line(36, "Charging stop requested", p.text);
    line(60,
         shutdown  ? "EXE: Request Shutdown"
         : healthy ? "EXE: Allow charging"
                   : "Check battery / power first",
         p.accent);
    line(84, shutdown ? "BACK: Stay on, charge off" : "BACK: Keep charging off", p.muted);
    line(113, "Shutdown: reconnect USB to wake", p.muted);
}
}
