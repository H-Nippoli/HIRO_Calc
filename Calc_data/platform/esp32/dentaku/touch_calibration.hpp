#pragma once
#include <cmath>
#include <cstdint>

struct TouchPoint {
    float x, y;
};
inline TouchPoint orientTouchPoint(TouchPoint point, int width, int height, bool rotate180) {
    return rotate180 ? TouchPoint{float(width - 1) - point.x, float(height - 1) - point.y} : point;
}
struct TouchCalibration {
    std::uint32_t magic = 0;
    float ax = 0, bx = 0, cx = 0, ay = 0, by = 0, cy = 0;
    bool valid() const {
        return magic == 0x53435431 && std::isfinite(ax) && std::isfinite(bx) && std::isfinite(cx) &&
               std::isfinite(ay) && std::isfinite(by) && std::isfinite(cy);
    }
    bool fit(const TouchPoint (&raw)[3], const TouchPoint (&screen)[3]) {
        const float dx1 = raw[1].x - raw[0].x, dy1 = raw[1].y - raw[0].y;
        const float dx2 = raw[2].x - raw[0].x, dy2 = raw[2].y - raw[0].y;
        const float determinant = dx1 * dy2 - dx2 * dy1;
        if (!std::isfinite(determinant) || std::abs(determinant) < 1000)
            return false;
        TouchCalibration candidate;
        auto solve = [&](float z0, float z1, float z2, float &a, float &b, float &c) {
            a = ((z1 - z0) * dy2 - (z2 - z0) * dy1) / determinant;
            b = (dx1 * (z2 - z0) - dx2 * (z1 - z0)) / determinant;
            c = z0 - a * raw[0].x - b * raw[0].y;
        };
        solve(screen[0].x, screen[1].x, screen[2].x, candidate.ax, candidate.bx, candidate.cx);
        solve(screen[0].y, screen[1].y, screen[2].y, candidate.ay, candidate.by, candidate.cy);
        candidate.magic = 0x53435431;
        if (!candidate.valid())
            return false;
        *this = candidate;
        return true;
    }
    TouchPoint map(TouchPoint raw) const {
        return {ax * raw.x + bx * raw.y + cx, ay * raw.x + by * raw.y + cy};
    }
    TouchPoint mapDisplay(TouchPoint raw, int width, int height, bool rotate180) const {
        return orientTouchPoint(map(raw), width, height, rotate180);
    }
    bool fitDisplay(const TouchPoint (&raw)[3], const TouchPoint (&screen)[3], int width,
                    int height, bool rotate180) {
        // Convert displayed targets back to the persistent rotation-1 basis.
        // Old calibration stays usable, and recalibration is never flipped twice.
        TouchPoint canonical[3];
        for (int i = 0; i < 3; ++i)
            canonical[i] = orientTouchPoint(screen[i], width, height, rotate180);
        return fit(raw, canonical);
    }
};
