#pragma once
#include <cstdint>

namespace dentaku::sd_diagnostics {
struct SdRiseResult {
    std::uint32_t cycles;
    bool high;
};

template <class Read, class Clock>
SdRiseResult waitForSdRise(Read read, Clock clock, std::uint32_t limit) {
    const auto started = std::uint32_t(clock());
    while (!read()) {
        const auto elapsed = std::uint32_t(clock()) - started;
        if (elapsed >= limit)
            return {elapsed, false};
    }
    const auto elapsed = std::uint32_t(clock()) - started;
    return {elapsed, elapsed < limit};
}
}

#if defined(ARDUINO) && CONFIG_IDF_TARGET_ESP32P4 && DENTAKU_USB_DEV_REBOOT
#include "sd_gpio_probe.hpp"
#include <esp_cpu.h>

namespace dentaku::sd_diagnostics {
// Same open-drain release principle as Espressif's sd_test_io example, with
// bounded polling and no ADC, SD commands, filesystem, or power-rail changes.
// https://github.com/espressif/esp-idf/blob/v5.5.5/examples/storage/sd_card/sdmmc/components/sd_card/sd_test_io.c
template <class Console> void probeSdLines(Console &console) {
    NativeGpioProbe cleanup;
    const gpio_num_t pins[]{gpio_num_t(board::sdClock), gpio_num_t(board::sdCommand),
                            gpio_num_t(board::sdD0),    gpio_num_t(board::sdD1),
                            gpio_num_t(board::sdD2),    gpio_num_t(board::sdD3)};
    const char *names[]{"CLK", "CMD", "D0", "D1", "D2", "D3"};
    console.println(
        "SD_LINES begin limit_cycles=10000 trials=3; CLK has no external pullup by design");
    auto lowMask = [&] {
        unsigned mask = 0;
        for (unsigned n = 0; n < 6; ++n)
            if (!gpio_get_level(pins[n]))
                mask |= 1u << n;
        return mask;
    };
    const auto baselineLow = lowMask();
    console.printf("SD_LINE_COUPLING baseline_low=0x%02x order=CLK,CMD,D0,D1,D2,D3\n", baselineLow);
    // No clock edges while CMD/DAT are pulled low. This observes coupling
    // between pads without needing a meter; it is not a continuity proof.
    for (unsigned i = 0; i < 6; ++i) {
        const auto pin = pins[i];
        gpio_set_level(pin, 1);
        gpio_set_direction(pin, GPIO_MODE_INPUT_OUTPUT_OD);
        gpio_set_level(pin, 0);
        delayMicroseconds(100);
        const auto low = lowMask();
        console.printf("SD_LINE_COUPLING driven=%s low=0x%02x extra_low=0x%02x\n", names[i], low,
                       low & ~baselineLow & ~(1u << i));
        gpio_set_level(pin, 1);
        gpio_set_direction(pin, GPIO_MODE_INPUT);
        gpio_pullup_en(pin);
        if (i == 0) {
            gpio_set_level(pin, 0);
            gpio_set_direction(pin, GPIO_MODE_INPUT_OUTPUT);
        }
        delayMicroseconds(100);
    }
    for (unsigned i = 0; i < 6; ++i) {
        const auto pin = pins[i];
        for (bool weak : {false, true}) {
            for (unsigned trial = 0; trial < 3; ++trial) {
                gpio_set_level(pin, 1);
                gpio_set_direction(pin, GPIO_MODE_INPUT_OUTPUT_OD);
                gpio_pulldown_dis(pin);
                if (weak)
                    gpio_pullup_en(pin);
                else
                    gpio_pullup_dis(pin);
                gpio_set_level(pin, 0);
                delayMicroseconds(100);
                const bool lowSeen = gpio_get_level(pin) == 0;
                gpio_set_level(pin, 1); // open-drain release, never drive high
                const auto rise = waitForSdRise([&] { return gpio_get_level(pin) != 0; },
                                                [] { return esp_cpu_get_cycle_count(); }, 10000u);
                gpio_set_direction(pin, GPIO_MODE_INPUT);
                gpio_pullup_en(pin);
                // Keep CLK low while checking CMD/DAT, especially DAT3.
                if (i == 0) {
                    gpio_set_level(pin, 0);
                    gpio_set_direction(pin, GPIO_MODE_INPUT_OUTPUT);
                }
                console.printf(
                    "SD_LINE role=%s gpio=%d weak=%u trial=%u low_seen=%u high=%u cycles=%u\n",
                    names[i], int(pin), unsigned(weak), trial, unsigned(lowSeen),
                    unsigned(rise.high), unsigned(rise.cycles));
            }
        }
        if (i != 0) {
            gpio_set_direction(pin, GPIO_MODE_INPUT);
            gpio_pullup_dis(pin);
            gpio_pulldown_en(pin);
            delayMicroseconds(100);
            const int down = gpio_get_level(pin);
            gpio_pulldown_dis(pin);
            gpio_pullup_en(pin);
            delayMicroseconds(100);
            console.printf("SD_LINE_BIAS role=%s gpio=%d with_weak_down=%d with_weak_up=%d\n",
                           names[i], int(pin), down, gpio_get_level(pin));
        }
    }
    console.println(
        "SD_LINES done; raw observations only, not a calibrated resistance measurement");
}
}
#endif
