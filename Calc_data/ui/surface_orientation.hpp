#pragma once
#include "calculator_shell.hpp"
#include "graph/surface.hpp"
#include <cmath>
namespace dentaku::ui {
inline bool isLightSurfaceBackground(uint16_t color) {
    const unsigned red = (color >> 11) & 0x1f, green = (color >> 5) & 0x3f, blue = color & 0x1f;
    return red * 299 + green * 587 + blue * 114 > 32000;
}
template <class Canvas>
void paintSurfaceOrientation(Canvas &c, const graph::SurfaceView &view, int top, Palette colors) {
    const int left = view.width - 78, cx = left + 36, cy = top + 39;
    c.fillRoundRect(left, top + 5, 72, 65, 6, colors.panel);
    const float co = std::cos(float(view.yaw)), si = std::sin(float(view.yaw)),
                sp = std::sin(float(view.pitch)), cp = std::cos(float(view.pitch));
    const float directions[][2] = {{co, -sp * si}, {-si, -sp * co}, {0, -cp}};
    const char *names[] = {"X", "Y", "Z"};
    const bool light = isLightSurfaceBackground(colors.background);
    const uint16_t axisColors[] = {light ? uint16_t(0xa800) : uint16_t(0xf800),
                                   light ? uint16_t(0x03a0) : uint16_t(0x07e0),
                                   light ? uint16_t(0x001f) : uint16_t(0x5dff)};
    for (unsigned i = 0; i < 3; ++i) {
        const float dx = directions[i][0], dy = directions[i][1];
        c.drawLine(cx - int(std::lround(dx * 12)), cy - int(std::lround(dy * 12)), cx, cy,
                   colors.muted);
        const int x = cx + int(std::lround(dx * 23)), y = cy + int(std::lround(dy * 23));
        c.drawLine(cx, cy, x, y, axisColors[i]);
        c.label(std::clamp(x + (dx >= 0 ? 2 : -7), left + 2, left + 62),
                std::clamp(y - 3, top + 7, top + 58), names[i], axisColors[i]);
    }
}
}
