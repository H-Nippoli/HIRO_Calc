#pragma once

#if defined(ARDUINO) && CONFIG_IDF_TARGET_ESP32P4 && DENTAKU_USB_DEV_REBOOT

#include "sd_gpio_probe.hpp"
#include <esp_err.h>
#include <algorithm>
#include <stdexcept>

namespace dentaku::sd_diagnostics {

class ScopedSdDrive {
  public:
    ScopedSdDrive() {
        if (gpio_get_drive_capability(clk_, &originalClk) != ESP_OK ||
            gpio_get_drive_capability(cmd_, &originalCmd) != ESP_OK)
            throw std::runtime_error("Cannot read SD output drive settings");
    }
    ~ScopedSdDrive() {
        restore();
    }
    ScopedSdDrive(const ScopedSdDrive &) = delete;
    ScopedSdDrive &operator=(const ScopedSdDrive &) = delete;

    bool apply(unsigned value) {
        if (value > unsigned(originalClk) || value > unsigned(originalCmd) || value > 2)
            return false;
        changed_ = true; // A partial failure still requires both originals restored.
        const auto cap = static_cast<gpio_drive_cap_t>(value);
        if (gpio_set_drive_capability(clk_, cap) != ESP_OK ||
            gpio_set_drive_capability(cmd_, cap) != ESP_OK)
            return false;
        gpio_drive_cap_t clk{}, cmd{};
        return gpio_get_drive_capability(clk_, &clk) == ESP_OK &&
               gpio_get_drive_capability(cmd_, &cmd) == ESP_OK && clk == cap && cmd == cap;
    }
    bool restore() noexcept {
        if (!changed_)
            return true;
        const auto clk = gpio_set_drive_capability(clk_, originalClk);
        const auto cmd = gpio_set_drive_capability(cmd_, originalCmd);
        if (clk != ESP_OK || cmd != ESP_OK)
            return false;
        gpio_drive_cap_t actualClk{}, actualCmd{};
        if (gpio_get_drive_capability(clk_, &actualClk) != ESP_OK ||
            gpio_get_drive_capability(cmd_, &actualCmd) != ESP_OK || actualClk != originalClk ||
            actualCmd != originalCmd)
            return false;
        changed_ = false;
        return true;
    }
    gpio_drive_cap_t originalClk{}, originalCmd{};

  private:
    static constexpr auto clk_ = gpio_num_t(board::sdClock);
    static constexpr auto cmd_ = gpio_num_t(board::sdCommand);
    bool changed_ = false;
};

// Test weaker edges independently of clock frequency. This does not measure
// ringing or prove a board fault, and never enables a production workaround.
// No SPI entry, data read/write command, power control, or filesystem access.
template <class Console> void probeSdNativeDrive(Console &console) {
    ScopedSdDrive drive;
    const auto maxCap = std::min({unsigned(drive.originalClk), unsigned(drive.originalCmd), 2u});
    console.printf(
        "SD_NATIVE_DRIVE begin original_clk=%u original_cmd=%u max_test=%u data_write=0\n",
        unsigned(drive.originalClk), unsigned(drive.originalCmd), maxCap);
    unsigned validCmd = 0, unexpected = 0, txErrors = 0, profiles = 0;
    const char *names[]{"CMD", "D0", "D1", "D2", "D3"};
    for (unsigned cap = 0; cap <= maxCap; ++cap) {
        for (const unsigned halfUs : {2u, 10u}) {
            NativeGpioProbe bus(halfUs);
            if (!drive.apply(cap))
                throw std::runtime_error("Cannot apply SD diagnostic output drive");
            ++profiles;
            delay(2);
            const auto started = micros();
            bus.idle(80);
            const auto elapsed = std::uint32_t(micros() - started);
            console.printf("SD_NATIVE_DRIVE profile drive=%u half_us=%u preamble_us=%u\n", cap,
                           halfUs, unsigned(elapsed));
            for (const std::uint32_t arg : {0x1aau, 0x155u}) {
                bus.send(0, 0);
                bus.idle(80);
                delay(2);
                bus.send(8, arg);
                const auto replies =
                    readNativeResponses<5>([&bus] { return bus.clockReadNativeLines(); });
                for (unsigned i = 0; i < replies.size(); ++i) {
                    const auto &reply = replies[i];
                    const bool valid =
                        validateNativeResponse(reply, 8) && responsePayload(reply) == arg;
                    if (valid) {
                        if (i == 0)
                            ++validCmd;
                        else
                            ++unexpected;
                    }
                    console.printf(
                        "SD_NATIVE_DRIVE_REPLY drive=%u half_us=%u arg=0x%08x line=%s received=%u valid=%u payload=0x%08x\n",
                        cap, halfUs, unsigned(arg), names[i], unsigned(reply.received),
                        unsigned(valid), unsigned(responsePayload(reply)));
                }
                bus.idle(8);
            }
            txErrors += bus.txErrors;
        }
    }
    // All per-profile buses have released their outputs before restoring drive.
    if (!drive.restore())
        throw std::runtime_error("Cannot restore SD output drive settings");
    console.printf(
        "SD_NATIVE_DRIVE done profiles=%u cmd_echoes=%u unexpected_echoes=%u tx_errors=%u restored=1\n",
        profiles, validCmd, unexpected, txErrors);
}

} // namespace dentaku::sd_diagnostics
#endif
