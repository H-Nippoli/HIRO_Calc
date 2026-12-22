#pragma once
#include "math_layout.hpp"
#include <algorithm>
#include <cstdint>

namespace dentaku::ui {
constexpr uint16_t mathRgb565(unsigned r, unsigned g, unsigned b) {
    return uint16_t(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
}

// Semantic accents are deliberately independent of the screen accent so names
// keep the same meaning across calculator, graph, units, and SD views.
inline uint16_t mathCommandColor(const DrawCommand &command, uint16_t foreground, bool light) {
    switch (command.role) {
    case MathRole::FunctionName:
        return light ? mathRgb565(0, 94, 163) : mathRgb565(116, 194, 255);
    case MathRole::MemoryName:
        return light ? mathRgb565(111, 55, 150) : mathRgb565(201, 158, 255);
    case MathRole::Normal:
    default:
        return foreground;
    }
}

// Reject whole off-screen glyphs/lines before invoking the LCD rasterizer.
// Keep crossing lines and inclusive endpoints; the rasterizer clips their pixels.
inline bool mathCommandVisible(const DrawCommand &command, int x, int y, const Rect &clip) {
    if (clip.width <= 0 || clip.height <= 0)
        return false;
    const auto left = std::int64_t(x) + std::min(command.x, command.x2);
    const auto right = std::int64_t(x) + std::max(command.x, command.x2);
    const auto top = std::int64_t(y) + std::min(command.y, command.y2);
    const auto bottom = std::int64_t(y) + std::max(command.y, command.y2);
    return left < std::int64_t(clip.x) + clip.width && right >= clip.x &&
           top < std::int64_t(clip.y) + clip.height && bottom >= clip.y;
}
} // namespace dentaku::ui
