#pragma once
#include "dentaku_config.hpp"
#include <array>

// MAIN LCD connector orientation revised 2026-11-06. Populate one MCU.
// Independent schematic reference: docs/BOARD_GPIO_20261106.csv.
namespace board {
#if DENTAKU_BOARD == DENTAKU_ESP32_S3_N16R8 && DENTAKU_WIRING == DENTAKU_WIRING_PROTOTYPE
// Verified experimental MSP2807 wiring, before the PCB pin migration.
constexpr int lcdCs = 4, lcdDc = 5, spiClock = 6, spiMosi = 7, spiMiso = 15;
constexpr int lcdReset = 16, lcdLed = DENTAKU_PROTOTYPE_BACKLIGHT_GPIO, touchCs = 17, touchIrq = 18;
constexpr int i2cSda = -1, i2cScl = -1, keypadIrq = -1, keypadReset = -1;
// Native SDMMC host uses separate wires, also with the experimental LCD.
constexpr int sdClock = 12, sdCommand = 13, sdD0 = 11, sdD1 = 10, sdD2 = 21, sdD3 = 14,
              sdDetect = 9;
constexpr int sdCs = lcdLed >= 0 ? -1 : 8, modeButton = 1, actionButton = 2, uartTx = 43,
              uartRx = 44;
constexpr bool prototype = true;
constexpr int chargerIrq = -1, batteryAlert = -1, rtcFout = -1, usbPhyOff = -1;
constexpr int usbDetect = -1;
#elif DENTAKU_BOARD == DENTAKU_ESP32_S3_N16R8
constexpr int lcdCs = 38, lcdDc = 39, spiClock = 47, spiMosi = 16, spiMiso = 41;
constexpr int lcdReset = 48, lcdLed = 40, touchCs = 42, touchIrq = 1;
constexpr int i2cSda = 4, i2cScl = 5, keypadIrq = 7, keypadReset = 6;
constexpr int sdClock = 12, sdCommand = 13, sdD0 = 11, sdD1 = 10, sdD2 = 21, sdD3 = 14;
constexpr int sdDetect = 9;
constexpr int chargerIrq = 18, batteryAlert = 17, rtcFout = 8, usbPhyOff = -1;
constexpr int usbDetect = 15;
// UART pads are not wired in the schematic; connect these for UART logging.
constexpr int uartTx = 43, uartRx = 44;
constexpr int sdCs = -1, modeButton = -1, actionButton = -1;
constexpr bool prototype = false;
#else
// Keep LCD/touch in package pins 12-20 (GPIO11-19), per the routing constraint.
constexpr int lcdCs = 11, lcdDc = 13, spiClock = 15, spiMosi = 14, spiMiso = 18;
constexpr int lcdReset = 12, lcdLed = 16, touchCs = 17, touchIrq = 19;
constexpr int i2cSda = 41, i2cScl = 42;
constexpr int keypadIrq = 27, keypadReset = 26;
constexpr int sdClock = 49, sdCommand = 50, sdD0 = 48, sdD1 = 47, sdD2 = 53, sdD3 = 52;
constexpr int sdDetect = 45;
constexpr int chargerIrq = 4, batteryAlert = 3, rtcFout = 33, usbPhyOff = 24;
constexpr int usbDetect = 21;
constexpr int uartTx = 37, uartRx = 38;
constexpr int sdCs = -1, modeButton = -1, actionButton = -1;
constexpr bool prototype = false;
#endif
constexpr unsigned i2cClockHz = 100000;
constexpr unsigned char keypadAddress = 0x34;
constexpr unsigned char chargerAddress = 0x6a;
constexpr unsigned keypadPollMs = 20;
constexpr int sdClockKHz = 20000;
constexpr int width = dentaku::config::width, height = dentaku::config::height;
constexpr auto lcdClockHz = dentaku::config::lcdClockHz;
constexpr std::uint32_t touchClockHz = 1000000;
struct Contact {
    const char *devkitLabel;
    int gpio;
    const char *role;
};
#if DENTAKU_BOARD == DENTAKU_ESP32_S3_N16R8 && DENTAKU_WIRING == DENTAKU_WIRING_PROTOTYPE
constexpr std::array<Contact, 19> contacts{
    {{"LCD", lcdCs, "LCD CS"},
     {"LCD", lcdDc, "LCD DC"},
     {"SPI", spiClock, "LCD/touch CLOCK"},
     {"SPI", spiMosi, "LCD/touch MOSI"},
     {"SPI", spiMiso, "Touch MISO"},
     {"LCD", lcdReset, "LCD RESET"},
     {"TOUCH", touchCs, "TOUCH CS"},
     {"TOUCH", touchIrq, "TOUCH IRQ"},
     {lcdLed >= 0 ? "LCD" : "SD", lcdLed >= 0 ? lcdLed : sdCs,
      lcdLed >= 0 ? "LCD backlight PWM" : "Unused SPI card CS"},
     {"KEY", modeButton, "MODE"},
     {"KEY", actionButton, "ACTION"},
     {"UART", uartTx, "UART TX"},
     {"UART", uartRx, "UART RX"},
     {"SDMMC", sdClock, "CLK"},
     {"SDMMC", sdCommand, "CMD"},
     {"SDMMC", sdD0, "D0"},
     {"SDMMC", sdD1, "D1"},
     {"SDMMC", sdD2, "D2"},
     {"SDMMC", sdD3, "D3"}}};
#else
constexpr std::array<Contact, 19> contacts{{{"LCD", lcdCs, "LCD CS"},
                                            {"LCD", lcdDc, "LCD DC"},
                                            {"SPI", spiClock, "LCD/touch CLOCK"},
                                            {"SPI", spiMosi, "LCD/touch MOSI"},
                                            {"SPI", spiMiso, "Touch MISO"},
                                            {"LCD", lcdReset, "LCD RESET"},
                                            {"LCD", lcdLed, "LCD backlight control"},
                                            {"TOUCH", touchCs, "TOUCH CS"},
                                            {"TOUCH", touchIrq, "TOUCH IRQ"},
                                            {"I2C", i2cSda, "SDA"},
                                            {"I2C", i2cScl, "SCL"},
                                            {"SDMMC", sdClock, "CLK"},
                                            {"SDMMC", sdCommand, "CMD"},
                                            {"SDMMC", sdD0, "D0"},
                                            {"SDMMC", sdD1, "D1"},
                                            {"SDMMC", sdD2, "D2"},
                                            {"SDMMC", sdD3, "D3"},
                                            {"UART", uartTx, "UART TX"},
                                            {"UART", uartRx, "UART RX"}}};
#endif
constexpr bool configured() {
    for (std::size_t i = 0; i < contacts.size(); ++i) {
        if (contacts[i].gpio < 0)
            return false;
        for (std::size_t j = i + 1; j < contacts.size(); ++j)
            if (contacts[i].gpio == contacts[j].gpio)
                return false;
    }
    const std::array<int, 8> optional{{keypadIrq, keypadReset, sdDetect, chargerIrq, batteryAlert,
                                       rtcFout, usbPhyOff, usbDetect}};
    for (std::size_t i = 0; i < optional.size(); ++i) {
        if (optional[i] < 0)
            continue;
        for (const auto &contact : contacts)
            if (optional[i] == contact.gpio)
                return false;
        for (std::size_t j = i + 1; j < optional.size(); ++j)
            if (optional[i] == optional[j])
                return false;
    }
    return true;
}
static_assert(configured(), "Peripheral GPIOs must be configured without duplicates");
} // namespace board
