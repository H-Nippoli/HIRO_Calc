#pragma once
#include <algorithm>
#include <cstdint>
#include <cstring>

namespace pixels {
struct Region {
    int x, y, width, height;
    bool empty() const {
        return width <= 0 || height <= 0;
    }
};
inline Region clip(Region r, int width, int height) {
    const int right = std::min(width, r.x + r.width);
    const int bottom = std::min(height, r.y + r.height);
    r.x = std::max(0, r.x);
    r.y = std::max(0, r.y);
    r.width = std::max(0, right - r.x);
    r.height = std::max(0, bottom - r.y);
    return r;
}
inline void fill(uint16_t *data, int width, int height, Region r, uint16_t color) {
    r = clip(r, width, height);
    if (r.empty())
        return;
    if (r.x == 0 && r.width == width)
        std::fill_n(data + r.y * width, r.height * width, color);
    else
        for (int y = r.y; y < r.y + r.height; ++y)
            std::fill_n(data + y * width + r.x, r.width, color);
}
inline Region difference(const uint16_t *current, const uint16_t *previous, int width, int height,
                         Region r) {
    r = clip(r, width, height);
    if (r.empty())
        return {0, 0, 0, 0};
    int left = r.x + r.width, right = r.x - 1;
    int top = r.y + r.height, bottom = r.y - 1;
    for (int y = r.y; y < r.y + r.height; ++y) {
        const auto *a = current + y * width;
        const auto *b = previous + y * width;
        if (std::memcmp(a + r.x, b + r.x, r.width * sizeof(uint16_t)) == 0)
            continue;
        int first = r.x, last = r.x + r.width - 1;
        while (first <= last && a[first] == b[first])
            ++first;
        while (last > first && a[last] == b[last])
            --last;
        left = std::min(left, first);
        right = std::max(right, last);
        top = std::min(top, y);
        bottom = y;
    }
    return {left, top, std::max(0, right - left + 1), std::max(0, bottom - top + 1)};
}

// Packed scratch must hold width * rows pixels. The callback completes each
// transfer before returning and may modify scratch (e.g. endian conversion).
// Snapshot the mirror first so it always describes the submitted RGB565 data.
template <class Send>
inline std::uint32_t flushBands(const uint16_t *current, uint16_t *previous, uint16_t *scratch,
                                int width, int height, Region requested, int rows,
                                bool synchronized, Send send) {
    if (rows <= 0)
        return 0;
    requested = synchronized ? clip(requested, width, height) : Region{0, 0, width, height};
    if (requested.empty())
        return 0;
    std::uint32_t count = 0;
    for (int y = requested.y; y < requested.y + requested.height; y += rows) {
        const Region band{requested.x, y, requested.width,
                          std::min(rows, requested.y + requested.height - y)};
        const auto dirty = synchronized ? difference(current, previous, width, height, band) : band;
        if (dirty.empty())
            continue;
        if (dirty.x == 0 && dirty.width == width) {
            const auto bytes = dirty.width * dirty.height * sizeof(uint16_t);
            std::memcpy(scratch, current + dirty.y * width, bytes);
            std::memcpy(previous + dirty.y * width, scratch, bytes);
        } else
            for (int row = 0; row < dirty.height; ++row) {
                const auto offset = (dirty.y + row) * width + dirty.x;
                auto *packed = scratch + row * dirty.width;
                std::memcpy(packed, current + offset, dirty.width * sizeof(uint16_t));
                std::memcpy(previous + offset, packed, dirty.width * sizeof(uint16_t));
            }
        send(dirty, scratch);
        count += dirty.width * dirty.height;
    }
    return count;
}
} // namespace pixels
