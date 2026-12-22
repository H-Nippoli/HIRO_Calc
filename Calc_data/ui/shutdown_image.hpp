#ifndef DENTAKU_UI_SHUTDOWN_IMAGE_HPP
#define DENTAKU_UI_SHUTDOWN_IMAGE_HPP

#include <stddef.h>
#include <stdint.h>

// Small, allocation-free BMP renderer for the shutdown screen. The callbacks
// are intentionally generic so an SD file and a host test can use the same
// parser. readAt(offset, dst, length) must return false on any short read;
// drawSpan(y, x, rgb565, count) paints one clipped horizontal span.
namespace shutdown_image {

static const size_t kMaxWidth = 480;

namespace detail {
inline uint16_t u16(const uint8_t *p) {
    return static_cast<uint16_t>(p[0]) | static_cast<uint16_t>(static_cast<uint16_t>(p[1]) << 8);
}
inline uint32_t u32(const uint8_t *p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}
inline uint16_t rgb565(uint8_t red, uint8_t green, uint8_t blue) {
    return static_cast<uint16_t>(((red & 0xF8u) << 8) | ((green & 0xFCu) << 3) | (blue >> 3));
}
} // namespace detail

// Renders a centered 24-bit or 32-bit uncompressed Windows BMP (BI_RGB).
// Larger images are rejected rather than cropped. Both top-down and
// bottom-up BMPs are accepted. The only pixel storage is one bounded row.
template <typename ReadAt, typename DrawSpan>
bool renderBmp(ReadAt &readAt, uint64_t fileSize, uint16_t screenWidth, uint16_t screenHeight,
               DrawSpan &drawSpan) {
    uint8_t header[54];
    if (fileSize < sizeof(header) || !readAt(0, header, sizeof(header)))
        return false;
    if (header[0] != 'B' || header[1] != 'M')
        return false;

    const uint32_t declaredSize = detail::u32(header + 2);
    const uint32_t pixelOffset = detail::u32(header + 10);
    const uint32_t dibSize = detail::u32(header + 14);
    if (dibSize < 40 || dibSize > 124)
        return false; // Bound header parsing.
    if (static_cast<uint64_t>(14) + dibSize > pixelOffset || pixelOffset > fileSize)
        return false;
    if (declaredSize > fileSize || declaredSize < pixelOffset)
        return false;

    const uint32_t rawWidth = detail::u32(header + 18);
    const uint32_t rawHeight = detail::u32(header + 22);
    if (rawWidth == 0 || (rawWidth & 0x80000000u) != 0 || rawHeight == 0 ||
        rawHeight == 0x80000000u)
        return false;
    const uint32_t width = rawWidth;
    const bool topDown = (rawHeight & 0x80000000u) != 0;
    const uint32_t height = topDown ? (~rawHeight + 1u) : rawHeight;
    const uint16_t planes = detail::u16(header + 26);
    const uint16_t bitsPerPixel = detail::u16(header + 28);
    const uint32_t compression = detail::u32(header + 30);
    if (planes != 1 || (bitsPerPixel != 24 && bitsPerPixel != 32) || compression != 0)
        return false;
    if (width > kMaxWidth || width > screenWidth || height > screenHeight)
        return false;

    const uint64_t bytesPerPixel = bitsPerPixel / 8;
    const uint64_t rawRowBytes = static_cast<uint64_t>(width) * bytesPerPixel;
    const uint64_t rowStride = (rawRowBytes + 3u) & ~static_cast<uint64_t>(3u);
    const uint64_t pixelEnd = static_cast<uint64_t>(pixelOffset) + rowStride * height;
    if (pixelEnd > fileSize || (declaredSize != 0 && pixelEnd > declaredSize))
        return false;
    if (rowStride > sizeof(uint8_t) * (kMaxWidth * 4 + 3))
        return false;

    const uint16_t x0 = static_cast<uint16_t>((screenWidth - width) / 2);
    const uint16_t y0 = static_cast<uint16_t>((screenHeight - height) / 2);
    uint8_t row[kMaxWidth * 4 + 3];
    uint16_t colors[kMaxWidth];
    for (uint32_t y = 0; y < height; ++y) {
        const uint32_t sourceY = topDown ? y : (height - 1u - y);
        const uint64_t offset = static_cast<uint64_t>(pixelOffset) + sourceY * rowStride;
        if (!readAt(offset, row, static_cast<size_t>(rowStride)))
            return false;
        for (uint32_t x = 0; x < static_cast<uint32_t>(width); ++x) {
            const uint8_t *pixel = row + x * bytesPerPixel;
            colors[x] = detail::rgb565(pixel[2], pixel[1], pixel[0]);
        }
        drawSpan(static_cast<uint16_t>(y0 + y), x0, colors, static_cast<uint16_t>(width));
    }
    return true;
}

} // namespace shutdown_image

#endif // DENTAKU_UI_SHUTDOWN_IMAGE_HPP
