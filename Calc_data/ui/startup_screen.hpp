#ifndef DENTAKU_UI_STARTUP_SCREEN_HPP
#define DENTAKU_UI_STARTUP_SCREEN_HPP

#include "calculator_shell.hpp"

namespace dentaku::ui {

// Prepare the built-in boot splash before illuminating the LCD backlight.
// This uses only the existing canvas primitives and keeps all artwork in code.
template <class Canvas>
void paintStartupScreen(Canvas &canvas, int width, int height, bool light,
                        const char *model = config::model) {
    const Palette colors = palette(light);
    const int unit = height >= 300 ? 4 : 3;
    canvas.fillScreen(colors.background);

    // A narrow multicolor edge and segmented rule give the screen a lively
    // identity without adding a bitmap asset or a full-screen gradient.
    canvas.fillRect(0, 0, unit + 1, height, colors.accent);
    canvas.fillRect(width / 2 - 18 * unit, 17 * unit, 10 * unit, unit, colors.accent);
    canvas.fillRect(width / 2 - 7 * unit, 17 * unit, 10 * unit, unit, colors.positive);
    canvas.fillRect(width / 2 + 4 * unit, 17 * unit, 10 * unit, unit, colors.warning);
    canvas.fillRect(width / 2 + 16 * unit, 17 * unit, 2 * unit, unit, colors.danger);

    // Compact calculator mark: screen, three key rows, and an equals key.
    const int iconX = width / 2 - 5 * unit;
    canvas.fillRect(iconX, 23 * unit, 10 * unit, 12 * unit, colors.panel);
    canvas.fillRect(iconX + unit, 24 * unit, 8 * unit, 3 * unit, colors.raised);
    canvas.fillRect(iconX + unit + 1, 25 * unit, 2 * unit, unit, colors.accent);
    canvas.fillRect(iconX + 5 * unit, 25 * unit, 2 * unit, unit, colors.positive);
    for (int row = 0; row < 2; ++row) {
        for (int col = 0; col < 3; ++col) {
            const uint16_t key = col == 0   ? colors.accent
                                 : col == 1 ? colors.positive
                                            : colors.warning;
            canvas.fillRect(iconX + 2 * unit + col * 2 * unit, 28 * unit + row * 2 * unit, unit + 1,
                            unit, key);
        }
    }
    canvas.fillRect(iconX + 2 * unit, 33 * unit, 6 * unit, unit - 1, colors.border);

    const char *brand = "DENTAKU";
    const int titleSize = 8 * unit;
    const int titleWidth = 7 * (titleSize / 2);
    canvas.text((width - titleWidth) / 2, 39 * unit, brand, colors.text, titleSize);

    int modelLength = 0;
    while (model[modelLength])
        ++modelLength;
    const int modelWidth = modelLength * 6;
    canvas.label((width - modelWidth) / 2, 51 * unit, model, colors.muted);

    const char *starting = "Starting...";
    const int startingWidth = 11 * 6;
    canvas.label((width - startingWidth) / 2, 60 * unit, starting, colors.accent);

    const int trackWidth = width - 32 * unit;
    const int trackX = (width - trackWidth) / 2;
    const int trackY = height - 11 * unit;
    canvas.fillRect(trackX, trackY, trackWidth, unit, colors.border);
    canvas.fillRect(trackX, trackY, trackWidth / 3, unit, colors.accent);
    canvas.fillRect(trackX + trackWidth / 3, trackY, trackWidth / 3, unit, colors.positive);
    canvas.fillRect(trackX + (trackWidth * 2) / 3, trackY, trackWidth - (trackWidth * 2) / 3, unit,
                    colors.warning);
}

} // namespace dentaku::ui

#endif // DENTAKU_UI_STARTUP_SCREEN_HPP
