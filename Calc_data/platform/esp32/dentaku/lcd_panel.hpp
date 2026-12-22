#pragma once
#include "board_config.hpp"
#include <Adafruit_ILI9341.h>
#include <SPI.h>
#include <algorithm>
#include <esp_heap_caps.h>
#include <initializer_list>

#if DENTAKU_LCD == DENTAKU_LCD_MSP2807
using LcdPanel = Adafruit_ILI9341;
#else
// ILI9488 4-wire SPI requires 18-bit (three-byte) pixel transfers.
// Framebuffer remains RGB565; conversion happens only for dirty pixels.
class LcdPanel {
  public:
    LcdPanel(SPIClass *spi, int dc, int cs, int reset)
        : spi_(spi), dc_(dc), cs_(cs), reset_(reset) {}
    void begin(uint32_t frequency) {
        frequency_ = frequency;
        pinMode(cs_, OUTPUT);
        pinMode(dc_, OUTPUT);
        pinMode(reset_, OUTPUT);
        digitalWrite(cs_, HIGH);
        digitalWrite(reset_, LOW);
        delay(20);
        digitalWrite(reset_, HIGH);
        delay(150);
        send(0x01, {});
        delay(150);
        send(0xe0, {0x00, 0x03, 0x09, 0x08, 0x16, 0x0a, 0x3f, 0x78, 0x4c, 0x09, 0x0a, 0x08, 0x16,
                    0x1a, 0x0f});
        send(0xe1, {0x00, 0x16, 0x19, 0x03, 0x0f, 0x05, 0x32, 0x45, 0x46, 0x04, 0x0e, 0x0d, 0x35,
                    0x37, 0x0f});
        send(0xc0, {0x17, 0x15});
        send(0xc1, {0x41});
        send(0xc5, {0x00, 0x12, 0x80});
        send(0x3a, {0x66});
        send(0xb0, {0x00});
        send(0xb1, {0xa0});
        send(0xb4, {0x02});
        send(0xb6, {0x02, 0x02});
        send(0xe9, {0x00});
        send(0xf7, {0xa9, 0x51, 0x2c, 0x82});
        send(0x11, {});
        delay(120);
        send(0x29, {});
        delay(20);
    }
    void setRotation(int rotation) {
        const uint8_t values[] = {0x48, 0x28, 0x88, 0xe8};
        send(0x36, {values[rotation & 3]});
    }
    void setSPISpeed(uint32_t hz) {
        frequency_ = hz;
    }
    void startWrite() {
        spi_->beginTransaction(SPISettings(frequency_, MSBFIRST, SPI_MODE0));
        digitalWrite(cs_, LOW);
    }
    void endWrite() {
        digitalWrite(cs_, HIGH);
        spi_->endTransaction();
    }
    void setAddrWindow(int x, int y, int w, int h) {
        command(0x2a);
        spi_->transfer16(x);
        spi_->transfer16(x + w - 1);
        command(0x2b);
        spi_->transfer16(y);
        spi_->transfer16(y + h - 1);
        command(0x2c);
    }
    void writePixels(uint16_t *source, uint32_t count) {
        uint8_t bytes[192];
        while (count) {
            unsigned n = std::min<uint32_t>(count, 64);
            for (unsigned i = 0; i < n; ++i) {
                uint16_t color = *source++;
                bytes[3 * i] = ((color >> 11) & 31) * 255 / 31;
                bytes[3 * i + 1] = ((color >> 5) & 63) * 255 / 63;
                bytes[3 * i + 2] = (color & 31) * 255 / 31;
            }
            spi_->writeBytes(bytes, n * 3);
            count -= n;
        }
    }

  private:
    SPIClass *spi_;
    int dc_, cs_, reset_;
    uint32_t frequency_ = 40000000;
    void command(uint8_t value) {
        digitalWrite(dc_, LOW);
        spi_->transfer(value);
        digitalWrite(dc_, HIGH);
    }
    void send(uint8_t value, std::initializer_list<uint8_t> bytes) {
        startWrite();
        command(value);
        for (auto byte : bytes)
            spi_->transfer(byte);
        endWrite();
    }
};
#endif
