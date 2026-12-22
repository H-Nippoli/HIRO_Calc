#pragma once
#include "bitmap_font.hpp"
#include "core/greek_letters.hpp"
#include <algorithm>
#include <cstdint>
#include <string_view>

namespace dentaku::ui::bitmap {
inline std::size_t utf8CellCount(std::string_view text) {
    std::size_t count = 0;
    for (std::size_t at = 0; at < text.size(); ++count)
        at = language::nextUtf8Offset(text, at);
    return count;
}
inline unsigned char rasterCharacter(std::string_view text, std::size_t at, std::size_t &bytes) {
    const auto ch = language::readUtf8(text, at);
    bytes = ch.bytes ? ch.bytes : 1;
    if (!ch.bytes)
        return at < text.size() ? static_cast<unsigned char>(text[at]) : '?';
    if (!language::isGreekLetter(ch.codepoint))
        return ch.codepoint < 256 ? static_cast<unsigned char>(ch.codepoint) : '?';
    // Greek codepoints are drawn by greekBitmap(), never as Latin transliterations.
    return '?';
}
inline bool greekBitmap(char32_t point, std::uint16_t columns[7]) {
    // Seven-column, nine-row silhouettes preserve distinct Greek letterforms.
    struct Glyph {
        char32_t point;
        unsigned char rows[9];
    };
    static constexpr Glyph glyphs[] = {
        {U'α', {0, 25, 38, 66, 66, 38, 25, 1, 0}},
        {U'β', {12, 18, 18, 28, 34, 33, 62, 32, 32}},
        {U'γ', {65, 34, 20, 8, 8, 8, 16, 32, 64}},
        {U'δ', {8, 14, 17, 33, 33, 33, 17, 14, 8}},
        {U'ε', {30, 33, 32, 30, 32, 32, 33, 30, 0}},
        {U'ζ', {31, 2, 4, 8, 16, 32, 32, 30, 0}},
        {U'η', {0, 0, 88, 100, 66, 66, 66, 2, 2}},
        {U'θ', {28, 34, 65, 65, 127, 65, 65, 34, 28}},
        {U'ϑ', {28, 34, 65, 73, 127, 65, 65, 34, 28}},
        {U'ι', {8, 8, 8, 8, 8, 8, 8, 8, 4}},
        {U'κ', {65, 66, 68, 72, 88, 68, 66, 65, 0}},
        {U'λ', {16, 8, 8, 20, 20, 34, 65, 0, 0}},
        {U'μ', {65, 65, 65, 65, 65, 65, 65, 62, 1}},
        {U'ν', {65, 65, 34, 34, 20, 20, 8, 8, 0}},
        {U'ξ', {62, 32, 16, 8, 16, 32, 16, 62, 0}},
        {U'ο', {28, 34, 65, 65, 65, 65, 34, 28, 0}},
        {U'π', {0, 127, 34, 34, 34, 34, 34, 33, 0}},
        {U'ρ', {60, 66, 65, 66, 60, 32, 32, 32, 16}},
        {U'σ', {0, 0, 62, 68, 66, 66, 60, 0, 0}},
        {U'ς', {0, 30, 32, 32, 30, 1, 33, 34, 28}},
        {U'τ', {127, 8, 8, 8, 8, 8, 8, 8, 0}},
        {U'υ', {65, 65, 65, 65, 65, 65, 34, 28, 8}},
        {U'φ', {8, 28, 42, 65, 65, 65, 42, 28, 8}},
        {U'χ', {65, 34, 20, 8, 20, 34, 65, 0, 0}},
        {U'ψ', {65, 65, 65, 65, 127, 8, 8, 8, 8}},
        {U'ω', {65, 65, 65, 73, 85, 85, 34, 20, 0}},
        {U'Α', {28, 34, 65, 65, 127, 65, 65, 65, 0}},
        {U'Β', {126, 65, 65, 126, 65, 65, 65, 126, 0}},
        {U'Γ', {127, 64, 64, 64, 64, 64, 64, 64, 64}},
        {U'Δ', {8, 20, 34, 34, 65, 65, 65, 127, 0}},
        {U'Ε', {127, 64, 64, 126, 64, 64, 64, 127, 0}},
        {U'Ζ', {127, 2, 4, 8, 16, 32, 64, 127, 0}},
        {U'Η', {65, 65, 65, 127, 65, 65, 65, 65, 0}},
        {U'Θ', {28, 34, 65, 65, 127, 65, 65, 34, 28}},
        {U'Ι', {127, 8, 8, 8, 8, 8, 8, 127, 0}},
        {U'Κ', {65, 66, 68, 120, 68, 66, 65, 65, 0}},
        {U'Λ', {4, 10, 17, 33, 65, 65, 65, 65, 0}},
        {U'Μ', {65, 99, 85, 73, 65, 65, 65, 65, 0}},
        {U'Ν', {65, 97, 81, 73, 69, 67, 65, 65, 0}},
        {U'Ξ', {127, 0, 127, 0, 127, 0, 127, 0, 0}},
        {U'Ο', {28, 34, 65, 65, 65, 65, 34, 28, 0}},
        {U'Π', {127, 65, 65, 65, 65, 65, 65, 65, 0}},
        {U'Ρ', {126, 65, 65, 126, 64, 64, 64, 64, 0}},
        {U'Σ', {127, 64, 32, 16, 8, 16, 32, 127, 0}},
        {U'Τ', {127, 8, 8, 8, 8, 8, 8, 8, 0}},
        {U'Υ', {65, 34, 20, 8, 8, 8, 8, 8, 0}},
        {U'Φ', {8, 28, 34, 65, 127, 65, 34, 28, 8}},
        {U'Χ', {65, 34, 20, 8, 20, 34, 65, 0, 0}},
        {U'Ψ', {65, 65, 65, 65, 127, 8, 8, 8, 8}},
        {U'Ω', {28, 34, 65, 65, 65, 65, 34, 65, 0}},
    };
    const Glyph *selected = nullptr;
    for (const auto &glyph : glyphs)
        if (glyph.point == point) {
            selected = &glyph;
            break;
        }
    if (!selected)
        return false;
    std::fill_n(columns, 7, 0);
    for (int y = 0; y < 9; ++y)
        for (int x = 0; x < 7; ++x)
            if (selected->rows[y] & (1u << (6 - x)))
                columns[x] |= static_cast<std::uint16_t>(1u << y);
    return true;
}
// Center the five ink columns on an odd pixel width. Symmetric glyphs (notably
// 0 and 8) must remain symmetric when the layout cell is not a multiple of six.
inline void rasterText(uint16_t *pixels, int width, int height, int clipX, int clipY, int clipWidth,
                       int clipHeight, int x, int y, std::string_view text, uint16_t color,
                       int cell, int size) {
    if (!pixels || cell <= 0 || cell > 64 || size <= 0 || size > 64)
        return;
    int left = std::max(0, clipX), right = std::min(width, clipX + clipWidth);
    int top = std::max({0, clipY, y}), bottom = std::min({height, clipY + clipHeight, y + size});
    if (left >= right || top >= bottom)
        return;
    // Scrolling a long result must cost only the visible characters, not its prefix.
    if (x < left) {
        auto skip = static_cast<std::size_t>((std::int64_t(left) - x) / cell);
        while (skip-- && !text.empty()) {
            const auto ch = language::readUtf8(text, 0);
            text.remove_prefix(ch.bytes ? ch.bytes : 1);
            x += cell;
        }
    }
    int inkWidth = std::max(1, cell - 1);
    if (inkWidth % 2 == 0)
        --inkWidth;
    const int offsetX = (cell - inkWidth) / 2;
    int asciiColumns[6];
    for (int i = 0; i <= 5; ++i)
        asciiColumns[i] = offsetX + (2 * i * inkWidth + 4) / 10;
    for (std::size_t at = 0; at < text.size();) {
        if (x >= right)
            break;
        std::size_t bytes = 1;
        const auto decoded = language::readUtf8(text, at);
        const auto character = rasterCharacter(text, at, bytes);
        at += bytes;
        if (x + cell > left) {
            std::uint16_t greekGlyph[7];
            const bool greek = decoded.bytes && language::isGreekLetter(decoded.codepoint) &&
                               greekBitmap(decoded.codepoint, greekGlyph);
            const auto *glyph = font + character * 5;
            constexpr int maxGlyphColumns = 64;
            std::uint16_t columnsInk[maxGlyphColumns]{};
            int columnBounds[maxGlyphColumns + 1];
            int glyphColumns = 5;
            if (greek) {
                const int greekInkWidth = cell <= 7 ? cell : cell - 1;
                const int greekOffsetX = (cell - greekInkWidth) / 2;
                glyphColumns = greekInkWidth;
                for (int column = 0; column < greekInkWidth; ++column) {
                    if (greekInkWidth <= 7) {
                        const int sourceBegin = column * 7 / greekInkWidth;
                        const int sourceEnd = (column + 1) * 7 / greekInkWidth;
                        for (int source = sourceBegin; source < sourceEnd; ++source)
                            columnsInk[column] |= greekGlyph[source];
                    } else {
                        const int source = column * 7 / greekInkWidth;
                        columnsInk[column] = greekGlyph[source];
                    }
                    columnBounds[column] = greekOffsetX + column;
                }
                columnBounds[greekInkWidth] = greekOffsetX + greekInkWidth;
            } else {
                for (int column = 0; column < 5; ++column)
                    columnsInk[column] = glyph[column];
                std::copy_n(asciiColumns, 6, columnBounds);
            }
            const int sourceHeight =
                greek                                                             ? 9
                : ((glyph[0] | glyph[1] | glyph[2] | glyph[3] | glyph[4]) & 0x80) ? 8
                                                                                  : 7;
            int inkHeight = std::max(1, size - 1);
            if (sourceHeight == 7 && inkHeight % 2 == 0)
                --inkHeight;
            const int offsetY = (size - inkHeight) / 2;
            int rows[10];
            for (int i = 0; i <= sourceHeight; ++i)
                rows[i] = offsetY + (2 * i * inkHeight + sourceHeight - 1) / (2 * sourceHeight);
            for (int row = 0; row < sourceHeight; ++row) {
                int firstY = std::max(top, y + rows[row]);
                int lastY = std::min(bottom, y + rows[row + 1]);
                if (firstY >= lastY)
                    continue;
                int column = 0;
                while (column < glyphColumns) {
                    while (column < glyphColumns && !(columnsInk[column] & (1u << row)))
                        ++column;
                    int first = column;
                    while (column < glyphColumns && (columnsInk[column] & (1u << row)))
                        ++column;
                    int firstX = std::max(left, x + columnBounds[first]);
                    int lastX = std::min(right, x + columnBounds[column]);
                    if (firstX < lastX)
                        for (int py = firstY; py < lastY; ++py)
                            std::fill_n(pixels + py * width + firstX, lastX - firstX, color);
                }
            }
        }
        x += cell;
    }
}
} // namespace dentaku::ui::bitmap
