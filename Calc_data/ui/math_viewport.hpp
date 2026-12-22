#pragma once
#include "math_layout.hpp"
#include <algorithm>
#include <cstdlib>

namespace dentaku::ui {
struct MathViewport {
    int x = 0, y = 0;
    void limit(int width, int height, int viewWidth, int viewHeight) {
        x = std::clamp(x, 0, std::max(0, width - viewWidth));
        y = std::clamp(y, 0, std::max(0, height - viewHeight));
    }
    void pan(int dx, int dy, int width, int height, int viewWidth, int viewHeight) {
        x += dx;
        y += dy;
        limit(width, height, viewWidth, viewHeight);
    }
    void follow(const Rect &cursor, int width, int height, int viewWidth, int viewHeight) {
        // The insertion point is at the left edge of a cursor stop.
        if (cursor.x + 2 - x > viewWidth)
            x = cursor.x + 2 - viewWidth;
        if (cursor.x - x < 0)
            x = cursor.x;
        if (cursor.y + cursor.height - y > viewHeight)
            y = cursor.y + cursor.height - viewHeight;
        if (cursor.y - y < 0)
            y = cursor.y;
        limit(width, height, viewWidth, viewHeight);
    }
};
// A short tap selects a cursor; a drag reads the expression without moving it.
// Accumulate movement until the threshold, so touch jitter does not become a drag.
struct MathDrag {
    bool active = false, moved = false;
    int startX = 0, startY = 0, lastX = 0, lastY = 0;
    void begin(int x, int y) {
        active = true;
        moved = false;
        startX = lastX = x;
        startY = lastY = y;
    }
    bool move(int x, int y, int &dx, int &dy) {
        if (!active)
            return false;
        if (!moved && std::abs(x - startX) < 6 && std::abs(y - startY) < 6)
            return false;
        if (x == lastX && y == lastY)
            return false;
        moved = true;
        dx = lastX - x;
        dy = lastY - y;
        lastX = x;
        lastY = y;
        return true;
    }
    void end() {
        active = false;
    }
};
} // namespace dentaku::ui
