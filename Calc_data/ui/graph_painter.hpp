#pragma once
#include "graph/graph.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace dentaku::ui {
namespace detail {
inline bool isLightGraphBackground(uint16_t color) {
    const unsigned red = (color >> 11) & 0x1f;
    const unsigned green = (color >> 5) & 0x3f;
    const unsigned blue = color & 0x1f;
    return red * 299 + green * 587 + blue * 114 > 32 * 1000;
}

inline uint16_t graphGridColor(uint16_t background, uint16_t requested, bool light) {
    const int requestedRed = (requested >> 11) & 0x1f;
    const int requestedGreen = (requested >> 5) & 0x3f;
    const int requestedBlue = requested & 0x1f;
    const int backgroundRed = (background >> 11) & 0x1f;
    const int backgroundGreen = (background >> 5) & 0x3f;
    const int backgroundBlue = background & 0x1f;
    if (std::abs(requestedRed - backgroundRed) + std::abs(requestedGreen - backgroundGreen) +
            std::abs(requestedBlue - backgroundBlue) <=
        10)
        return requested;

    int red = backgroundRed;
    int green = backgroundGreen;
    int blue = backgroundBlue;
    red = std::clamp(red + (light ? -3 : 2), 0, 31);
    green = std::clamp(green + (light ? -5 : 4), 0, 63);
    blue = std::clamp(blue + (light ? -3 : 2), 0, 31);
    return uint16_t((red << 11) | (green << 5) | blue);
}
} // namespace detail

// Shared by curve strokes and the numbered function tabs; first two colors
// remain caller-controlled for the existing painter interface.
inline uint16_t graphSeriesColor(std::size_t series, bool light, uint16_t primary,
                                 uint16_t secondary) {
    const uint16_t colors[] = {primary,
                               secondary,
                               light ? uint16_t(0xb100) : uint16_t(0xfc51),
                               light ? uint16_t(0x0368) : uint16_t(0x77b5),
                               light ? uint16_t(0x3036) : uint16_t(0x9cdf),
                               light ? uint16_t(0x9831) : uint16_t(0xfcbf),
                               light ? uint16_t(0x6a60) : uint16_t(0xeed1),
                               light ? uint16_t(0x0330) : uint16_t(0x6f3e)};
    return colors[series % 8];
}
// The one-pixel 3D mesh needs more luminance than the application's pink UI
// accent. Keep it pale cyan on dark panels and deep blue on light panels.
inline uint16_t surfaceSeriesColor(std::size_t series, bool light) {
    return graphSeriesColor(series, light, light ? uint16_t(0x0214) : uint16_t(0x775f),
                            light ? uint16_t(0x81a0) : uint16_t(0xfece));
}

template <class Canvas>
void paintGraph(Canvas &canvas, const graph::GraphFrame &frame, int top, uint16_t background,
                uint16_t grid, uint16_t axes, uint16_t curve, uint16_t secondary, uint16_t text) {
    const bool light = detail::isLightGraphBackground(background);
    const uint16_t gridColor = detail::graphGridColor(background, grid, light);
    auto lines = [&](const auto &segments, uint16_t color, bool series) {
        for (const auto &segment : segments)
            canvas.drawLine(std::lround(segment.x1), top + std::lround(segment.y1),
                            std::lround(segment.x2), top + std::lround(segment.y2),
                            series ? graphSeriesColor(segment.series, light, curve, secondary)
                                   : color);
    };
    lines(frame.grid, gridColor, false);
    lines(frame.axes, axes, false);
    lines(frame.curves, curve, true);
    lines(frame.tickMarks, axes, false);
    for (const auto &label : frame.labels) {
        canvas.fillRect(label.x - 1, top + label.y - 1, int(label.text.size()) * 6 + 2, 10,
                        background);
        canvas.label(label.x, top + label.y, label.text, text);
    }
}
} // namespace dentaku::ui
