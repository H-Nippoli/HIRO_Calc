#pragma once

#if defined(ARDUINO)

#include <driver/sdmmc_host.h>

#include <cstdint>
#include <stdexcept>

namespace dentaku::storage {

struct SdBusPins {
    int clk;
    int cmd;
    int d0;
    int d1;
    int d2;
    int d3;
};

struct SdBusConfig {
    sdmmc_host_t host;
    sdmmc_slot_config_t slot;
};

inline SdBusConfig makeSdBusConfig(const SdBusPins &pins, unsigned width, unsigned clockKHz,
                                   bool internalPullups = false) {
    if (width != 1 && width != 4) {
        throw std::invalid_argument("SD bus width must be 1 or 4");
    }
    if (clockKHz == 0) {
        throw std::invalid_argument("SD clock frequency must be nonzero");
    }

    SdBusConfig config{SDMMC_HOST_DEFAULT(), SDMMC_SLOT_CONFIG_DEFAULT()};
    constexpr std::uint32_t widthFlags =
        SDMMC_HOST_FLAG_1BIT | SDMMC_HOST_FLAG_4BIT | SDMMC_HOST_FLAG_8BIT | SDMMC_HOST_FLAG_DDR;
    config.host.flags &= ~widthFlags;
    config.host.flags |= SDMMC_HOST_FLAG_1BIT;
    if (width == 4) {
        config.host.flags |= SDMMC_HOST_FLAG_4BIT;
    }
    config.host.slot = SDMMC_HOST_SLOT_1;
    config.host.max_freq_khz = clockKHz;

    config.slot.clk = static_cast<gpio_num_t>(pins.clk);
    config.slot.cmd = static_cast<gpio_num_t>(pins.cmd);
    config.slot.d0 = static_cast<gpio_num_t>(pins.d0);
    config.slot.d1 = width == 4 ? static_cast<gpio_num_t>(pins.d1) : GPIO_NUM_NC;
    config.slot.d2 = width == 4 ? static_cast<gpio_num_t>(pins.d2) : GPIO_NUM_NC;
    config.slot.d3 = width == 4 ? static_cast<gpio_num_t>(pins.d3) : GPIO_NUM_NC;
    config.slot.d4 = GPIO_NUM_NC;
    config.slot.d5 = GPIO_NUM_NC;
    config.slot.d6 = GPIO_NUM_NC;
    config.slot.d7 = GPIO_NUM_NC;
    config.slot.cd = SDMMC_SLOT_NO_CD;
    config.slot.wp = SDMMC_SLOT_NO_WP;
    config.slot.width = static_cast<std::uint8_t>(width);
    if (internalPullups) {
        config.slot.flags |= SDMMC_SLOT_FLAG_INTERNAL_PULLUP;
    } else {
        config.slot.flags &= ~SDMMC_SLOT_FLAG_INTERNAL_PULLUP;
    }
    return config;
}

} // namespace dentaku::storage

#endif // defined(ARDUINO)
