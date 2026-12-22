#pragma once
#include "board_config.hpp"
#include "lcd_panel.hpp"
#include "pixel_buffer.hpp"
#include "ui/bitmap_raster.hpp"
#include "ui/math_painter.hpp"
#include <Adafruit_GFX.h>
#include <DentakuPortable.h>
#include <algorithm>
#include <esp_heap_caps.h>

class DisplayBuffer : public Adafruit_GFX {
  public:
    DisplayBuffer() : Adafruit_GFX(board::width, board::height) {}
    ~DisplayBuffer() {
        heap_caps_free(pixels_);
        heap_caps_free(sent_);
        heap_caps_free(transfer_);
    }
    bool begin() {
        pixels_ = static_cast<uint16_t *>(heap_caps_calloc(
            board::width * board::height, sizeof(uint16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        sent_ = static_cast<uint16_t *>(heap_caps_calloc(
            board::width * board::height, sizeof(uint16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        transfer_ = static_cast<uint16_t *>(
            heap_caps_malloc(board::width * dentaku::config::transferRows * sizeof(uint16_t),
                             MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
        return pixels_ && sent_ && transfer_;
    }
    void drawPixel(int16_t x, int16_t y, uint16_t color) override {
        if (pixels_ && x >= 0 && y >= 0 && x < width() && y < height() && x >= clip_.x &&
            y >= clip_.y && x < clip_.x + clip_.width && y < clip_.y + clip_.height)
            pixels_[y * board::width + x] = color;
    }
    uint16_t *pixels() {
        return pixels_;
    }
    void fillRect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t color) override {
        if (pixels_) {
            int left = std::max<int>(x, clip_.x), top = std::max<int>(y, clip_.y);
            int right = std::min<int>(x + w, clip_.x + clip_.width);
            int bottom = std::min<int>(y + h, clip_.y + clip_.height);
            if (right > left && bottom > top)
                pixels::fill(pixels_, board::width, board::height,
                             {left, top, right - left, bottom - top}, color);
        }
    }
    void fillScreen(uint16_t color) override {
        fillRect(0, 0, board::width, board::height, color);
    }
    void drawFastHLine(int16_t x, int16_t y, int16_t w, uint16_t color) override {
        fillRect(x, y, w, 1, color);
    }
    void drawFastVLine(int16_t x, int16_t y, int16_t h, uint16_t color) override {
        fillRect(x, y, 1, h, color);
    }
    void writeFillRect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t color) override {
        fillRect(x, y, w, h, color);
    }
    void writeFastHLine(int16_t x, int16_t y, int16_t w, uint16_t color) override {
        fillRect(x, y, w, 1, color);
    }
    void writeFastVLine(int16_t x, int16_t y, int16_t h, uint16_t color) override {
        fillRect(x, y, 1, h, color);
    }
    void clip(int x, int y, int w, int h) {
        clip_ = pixels::clip({x, y, w, h}, board::width, board::height);
    }
    void resetClip() {
        clip_ = {0, 0, board::width, board::height};
    }
    void invalidate() {
        synchronized_ = false;
    }
    std::uint32_t lastPixels() const {
        return lastPixels_;
    }
    void flush(LcdPanel &lcd, int x = 0, int y = 0, int w = board::width, int h = board::height) {
        lastPixels_ = 0;
        if (!pixels_ || !sent_ || !transfer_)
            return;
        // Preserve each model's dirty-band geometry and scratch size. Copy the
        // mirror from internal scratch and acquire the shared SPI bus once.
        bool started = false;
        lastPixels_ = pixels::flushBands(pixels_, sent_, transfer_, board::width, board::height,
                                         {x, y, w, h}, dentaku::config::transferRows, synchronized_,
                                         [&](pixels::Region region, uint16_t *data) {
                                             if (!started) {
                                                 lcd.startWrite();
                                                 started = true;
                                             }
                                             lcd.setAddrWindow(region.x, region.y, region.width,
                                                               region.height);
                                             lcd.writePixels(data, region.width * region.height);
                                         });
        if (started)
            lcd.endWrite();
        synchronized_ = true;
    }

    void label(int x, int y, const std::string &value, uint16_t color) {
        dentaku::ui::bitmap::rasterText(pixels_, board::width, board::height, clip_.x, clip_.y,
                                        clip_.width, clip_.height, x, y, value, color, 6, 8);
    }
    void text(int x, int y, const std::string &value, uint16_t color, int size) {
        dentaku::ui::bitmap::rasterText(pixels_, board::width, board::height, clip_.x, clip_.y,
                                        clip_.width, clip_.height, x, y, value, color, size / 2,
                                        size);
    }
    void math(const dentaku::ui::MathLayout &layout, int x, int y, uint16_t color) {
        // Scale the builtin 6x8 bitmap cell to the exact layout engine's cell metrics.
        // The math foreground is the fixed text color from the active light/dark palette.
        const bool light = ((color >> 11) & 0x1f) < 16;
        for (const auto &cmd : layout.commands) {
            if (!dentaku::ui::mathCommandVisible(cmd, x, y,
                                                 {clip_.x, clip_.y, clip_.width, clip_.height}))
                continue;
            const auto commandColor = dentaku::ui::mathCommandColor(cmd, color, light);
            if (cmd.kind == dentaku::ui::DrawKind::Text) {
                dentaku::ui::bitmap::rasterText(pixels_, board::width, board::height, clip_.x,
                                                clip_.y, clip_.width, clip_.height, x + cmd.x,
                                                y + cmd.y, cmd.text, commandColor, cmd.fontSize / 2,
                                                cmd.fontSize);
            } else if (cmd.kind == dentaku::ui::DrawKind::Line)
                drawLine(x + cmd.x, y + cmd.y, x + cmd.x2, y + cmd.y2, commandColor);
            else
                drawRect(x + cmd.x, y + cmd.y, cmd.x2 - cmd.x + 1, cmd.y2 - cmd.y + 1,
                         commandColor);
        }
    }

  private:
    pixels::Region clip_{0, 0, board::width, board::height};
    uint16_t *pixels_ = nullptr;
    uint16_t *sent_ = nullptr;
    uint16_t *transfer_ = nullptr;
    bool synchronized_ = false;
    std::uint32_t lastPixels_ = 0;
};
