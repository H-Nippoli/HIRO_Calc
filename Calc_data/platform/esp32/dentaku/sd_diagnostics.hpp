#pragma once

#if defined(ARDUINO)

#include "dentaku_pins.hpp"
#include "sd_command_trace.hpp"
#include "sd_bus_config.hpp"

#include <Arduino.h>
#include <driver/gpio.h>
#include <driver/sdspi_host.h>
#include <driver/sdmmc_host.h>
#include <driver/spi_master.h>
#include <esp_err.h>
#include <esp_heap_caps.h>
#include <soc/soc_caps.h>
#include <sdmmc_cmd.h>

#include <cinttypes>
#include <cstdint>

namespace dentaku::sd_diagnostics {

inline const char *errName(esp_err_t error) {
    return esp_err_to_name(error);
}

// Used only by the synchronous, idle-only probe. The wrapped transaction is
// called exactly once, and no console I/O is done in the timed transaction.
template <class Console> class ScopedCommandTrace {
  public:
    ScopedCommandTrace(sdmmc_host_t &host, bool enabled)
        : host_(host), enabled_(enabled && host.do_transaction) {
        if (enabled_) {
            records_.reset();
            original_ = host.do_transaction;
            host.do_transaction = transaction;
        }
    }
    ~ScopedCommandTrace() {
        if (enabled_) {
            host_.do_transaction = original_;
            original_ = nullptr;
        }
    }
    ScopedCommandTrace(const ScopedCommandTrace &) = delete;
    ScopedCommandTrace &operator=(const ScopedCommandTrace &) = delete;
    void dump(Console &console) {
        if (!enabled_)
            return;
        const auto print = [&](const CommandTrace::Entry &e) {
            console.printf(
                "SD_CMD cmd=%u arg=0x%08x flags=0x%08x ret=0x%x error=0x%x response=%08x,%08x,%08x,%08x us=%u\n",
                unsigned(e.opcode), unsigned(e.argument), unsigned(e.flags),
                unsigned(e.return_code), unsigned(e.error_field), unsigned(e.response[0]),
                unsigned(e.response[1]), unsigned(e.response[2]), unsigned(e.response[3]),
                unsigned(e.elapsed_us));
        };
        for (std::size_t i = 0; i < records_.size(); ++i)
            print(records_[i]);
        console.printf("SD_CMD stored=%u suppressed=%u\n", unsigned(records_.size()),
                       unsigned(records_.suppressed()));
        if (records_.hasLatest())
            print(records_.latest());
    }

  private:
    static esp_err_t transaction(int slot, sdmmc_command_t *command) {
        const auto started = micros();
        const auto result = original_(slot, command);
        records_.record(std::uint8_t(command->opcode), command->arg, command->flags,
                        command->response, command->error, result,
                        std::uint32_t(micros() - started));
        return result;
    }
    sdmmc_host_t &host_;
    bool enabled_;
    inline static CommandTrace records_;
    inline static esp_err_t (*original_)(int, sdmmc_command_t *) = nullptr;
};

template <class Console>
void probeSdReadOnly(Console &console, bool internalPullups, bool traceCommands = false) {
    const gpio_num_t pins[] = {
        static_cast<gpio_num_t>(board::sdCommand), static_cast<gpio_num_t>(board::sdD0),
        static_cast<gpio_num_t>(board::sdD1),      static_cast<gpio_num_t>(board::sdD2),
        static_cast<gpio_num_t>(board::sdD3),
    };
    // Release the matrix pins left by SD_MMC.end(), then sample only external
    // bias. Do not turn on MCU pull-ups here; this is the pull-up diagnostic.
    int levels[5] = {-1, -1, -1, -1, -1};
    for (size_t i = 0; i < 5; ++i) {
        if (!GPIO_IS_VALID_GPIO(pins[i])) {
            continue;
        }
        gpio_reset_pin(pins[i]);
        gpio_set_direction(pins[i], GPIO_MODE_INPUT);
        gpio_pullup_dis(pins[i]);
        gpio_pulldown_dis(pins[i]);
        levels[i] = gpio_get_level(pins[i]);
    }
    const int detect =
        board::sdDetect >= 0 ? gpio_get_level(static_cast<gpio_num_t>(board::sdDetect)) : -1;
    console.printf(
        "SD_PROBE pins CMD=%d D0=%d D1=%d D2=%d D3=%d detect_gpio=%d level=%d pullups=%s\n",
        levels[0], levels[1], levels[2], levels[3], levels[4], board::sdDetect, detect,
        internalPullups ? "internal" : "external-only");
    if (internalPullups) {
        // DAT3 must also remain high during CMD0 to select native SD mode,
        // even though only DAT0 is used for the one-bit data transfer.
        for (auto pin : pins)
            if (GPIO_IS_VALID_GPIO(pin))
                gpio_pullup_en(pin);
        delayMicroseconds(50);
    }

    auto bus = dentaku::storage::makeSdBusConfig(
        {board::sdClock, board::sdCommand, board::sdD0, board::sdD1, board::sdD2, board::sdD3}, 1,
        SDMMC_FREQ_PROBING, internalPullups);
    auto &host = bus.host;
    const auto &slot = bus.slot;

    bool hostReady = false;
    bool slotReady = false;
    esp_err_t error = host.init();
    console.printf("SD_PROBE host_init: %s (0x%x)\n", errName(error), static_cast<unsigned>(error));
    if (error == ESP_OK) {
        hostReady = true;
        error = sdmmc_host_init_slot(host.slot, &slot);
        console.printf("SD_PROBE slot_init: %s (0x%x)\n", errName(error),
                       static_cast<unsigned>(error));
        if (error == ESP_OK) {
            slotReady = true;
            ScopedCommandTrace<Console> commandTrace(host, traceCommands);
            sdmmc_card_t card{};
            error = sdmmc_card_init(&host, &card);
            console.printf("SD_PROBE card_init: %s (0x%x)\n", errName(error),
                           static_cast<unsigned>(error));
            if (error == ESP_OK) {
                const uint64_t capacityBytes = static_cast<uint64_t>(card.csd.capacity) *
                                               static_cast<uint64_t>(card.csd.sector_size);
                console.printf(
                    "SD_PROBE card: type=%s sectors=%d sector_bytes=%d capacity_bytes=%" PRIu64
                    " cid_mfg=0x%x cid_oem=0x%x cid_name=%s cid_rev=%d cid_serial=0x%x ocr=0x%08" PRIx32
                    "\n",
                    card.is_mmc ? "MMC" : "SD", card.csd.capacity, card.csd.sector_size,
                    capacityBytes, card.cid.mfg_id, card.cid.oem_id, card.cid.name,
                    card.cid.revision, static_cast<unsigned>(card.cid.serial), card.ocr);

                // One read-only sector verifies the data path without mounting
                // VFS/FatFs, writing, formatting, or publishing USB storage.
                if (card.csd.sector_size == 512) {
                    alignas(16) uint8_t sector0[512]{};
                    const esp_err_t readError = sdmmc_read_sectors(&card, sector0, 0, 1);
                    console.printf("SD_PROBE lba0_read: %s (0x%x)", errName(readError),
                                   static_cast<unsigned>(readError));
                    if (readError == ESP_OK) {
                        console.printf(" bytes=%02x %02x %02x %02x %02x %02x %02x %02x", sector0[0],
                                       sector0[1], sector0[2], sector0[3], sector0[4], sector0[5],
                                       sector0[6], sector0[7]);
                    }
                    console.println();
                } else {
                    console.printf("SD_PROBE lba0_read: skipped unexpected sector size %d\n",
                                   card.csd.sector_size);
                }
            }
            commandTrace.dump(console);
        }
    }

    if (slotReady) {
        const esp_err_t cleanup = (host.flags & SDMMC_HOST_FLAG_DEINIT_ARG) && host.deinit_p
                                      ? host.deinit_p(host.slot)
                                      : host.deinit();
        console.printf("SD_PROBE host_deinit_slot: %s (0x%x)\n", errName(cleanup),
                       static_cast<unsigned>(cleanup));
    } else if (hostReady) {
        // The slot callback is a union member with a different signature;
        // use the global no-argument API if slot initialization did not finish.
        const esp_err_t cleanup = sdmmc_host_deinit();
        console.printf("SD_PROBE host_deinit: %s (0x%x)\n", errName(cleanup),
                       static_cast<unsigned>(cleanup));
    }
}

// Probe the same physical card using SPI3 so the LCD's SPI2 bus remains
// untouched. This is a read-only transport diagnostic; it never mounts FatFs.
template <class Console> void probeSdSpiReadOnly(Console &console, bool traceCommands = false) {
#if defined(CONFIG_IDF_TARGET_ESP32P4) && SOC_SPI_PERIPH_NUM > 2
    const gpio_num_t pins[] = {
        static_cast<gpio_num_t>(board::sdCommand), static_cast<gpio_num_t>(board::sdD0),
        static_cast<gpio_num_t>(board::sdD1),      static_cast<gpio_num_t>(board::sdD2),
        static_cast<gpio_num_t>(board::sdD3),
    };
    const char *const names[] = {"CMD/MOSI", "D0/MISO", "D1", "D2", "D3/CS"};
    int levels[5] = {-1, -1, -1, -1, -1};
    for (size_t i = 0; i < 5; ++i) {
        if (!GPIO_IS_VALID_GPIO(pins[i]))
            continue;
        gpio_reset_pin(pins[i]);
        gpio_set_direction(pins[i], GPIO_MODE_INPUT);
        gpio_pullup_dis(pins[i]);
        gpio_pulldown_dis(pins[i]);
        levels[i] = gpio_get_level(pins[i]);
    }
    console.printf("SD_SPI_PROBE external_levels %s=%d %s=%d %s=%d %s=%d %s=%d\n", names[0],
                   levels[0], names[1], levels[1], names[2], levels[2], names[3], levels[3],
                   names[4], levels[4]);

    constexpr spi_host_device_t spiHost = SPI3_HOST;
    spi_bus_config_t bus{};
    bus.mosi_io_num = board::sdCommand;
    bus.miso_io_num = board::sdD0;
    bus.sclk_io_num = board::sdClock;
    bus.quadwp_io_num = GPIO_NUM_NC;
    bus.quadhd_io_num = GPIO_NUM_NC;
    bus.max_transfer_sz = 512;

    sdmmc_host_t host = SDSPI_HOST_DEFAULT();
    host.slot = spiHost;
    host.max_freq_khz = SDMMC_FREQ_PROBING;
    sdspi_device_config_t device = SDSPI_DEVICE_CONFIG_DEFAULT();
    device.host_id = spiHost;
    device.gpio_cs = static_cast<gpio_num_t>(board::sdD3);
    device.gpio_cd = SDSPI_SLOT_NO_CD;
    device.gpio_wp = SDSPI_SLOT_NO_WP;
    device.gpio_int = SDSPI_SLOT_NO_INT;

    bool busReady = false;
    bool spiHostReady = false;
    bool deviceReady = false;
    esp_err_t error = spi_bus_initialize(spiHost, &bus, SPI_DMA_CH_AUTO);
    console.printf("SD_SPI_PROBE bus_init(SPI3): %s (0x%x)\n", errName(error),
                   static_cast<unsigned>(error));
    if (error == ESP_OK) {
        busReady = true;
        error = host.init();
        console.printf("SD_SPI_PROBE host_init: %s (0x%x)\n", errName(error),
                       static_cast<unsigned>(error));
        if (error == ESP_OK) {
            spiHostReady = true;
            sdspi_dev_handle_t handle = 0;
            error = sdspi_host_init_device(&device, &handle);
            console.printf("SD_SPI_PROBE device_init: %s (0x%x)\n", errName(error),
                           static_cast<unsigned>(error));
            if (error == ESP_OK) {
                deviceReady = true;
                host.slot = handle;
                ScopedCommandTrace<Console> commandTrace(host, traceCommands);
                sdmmc_card_t card{};
                error = sdmmc_card_init(&host, &card);
                console.printf("SD_SPI_PROBE card_init: %s (0x%x)\n", errName(error),
                               static_cast<unsigned>(error));
                if (error == ESP_OK) {
                    const uint64_t capacityBytes = static_cast<uint64_t>(card.csd.capacity) *
                                                   static_cast<uint64_t>(card.csd.sector_size);
                    console.printf(
                        "SD_SPI_PROBE card: type=%s sectors=%d sector_bytes=%d capacity_bytes=%" PRIu64
                        " cid_mfg=0x%x cid_oem=0x%x cid_name=%s cid_rev=%d cid_serial=0x%x ocr=0x%08" PRIx32
                        "\n",
                        card.is_mmc ? "MMC" : "SD", card.csd.capacity, card.csd.sector_size,
                        capacityBytes, card.cid.mfg_id, card.cid.oem_id, card.cid.name,
                        card.cid.revision, static_cast<unsigned>(card.cid.serial), card.ocr);

                    if (card.csd.sector_size == 512) {
                        auto *sector0 = static_cast<uint8_t *>(heap_caps_malloc(
                            static_cast<size_t>(card.csd.sector_size), MALLOC_CAP_DMA));
                        if (sector0 != nullptr) {
                            const esp_err_t readError = sdmmc_read_sectors(&card, sector0, 0, 1);
                            console.printf("SD_SPI_PROBE lba0_read: %s (0x%x)", errName(readError),
                                           static_cast<unsigned>(readError));
                            if (readError == ESP_OK) {
                                console.printf(" bytes=%02x %02x %02x %02x %02x %02x %02x %02x",
                                               sector0[0], sector0[1], sector0[2], sector0[3],
                                               sector0[4], sector0[5], sector0[6], sector0[7]);
                            }
                            console.println();
                            heap_caps_free(sector0);
                        } else {
                            console.println("SD_SPI_PROBE lba0_read: DMA allocation failed");
                        }
                    } else {
                        console.println("SD_SPI_PROBE lba0_read: skipped invalid sector size");
                    }
                }
                commandTrace.dump(console);
            }
        }
    }

    if (deviceReady) {
        const esp_err_t cleanup = host.deinit_p(host.slot);
        console.printf("SD_SPI_PROBE device_deinit: %s (0x%x)\n", errName(cleanup),
                       static_cast<unsigned>(cleanup));
    }
    if (spiHostReady) {
        const esp_err_t cleanup = sdspi_host_deinit();
        console.printf("SD_SPI_PROBE host_deinit: %s (0x%x)\n", errName(cleanup),
                       static_cast<unsigned>(cleanup));
    }
    if (busReady) {
        const esp_err_t cleanup = spi_bus_free(spiHost);
        console.printf("SD_SPI_PROBE bus_free: %s (0x%x)\n", errName(cleanup),
                       static_cast<unsigned>(cleanup));
    }
#else
    console.println("SD_SPI_PROBE unsupported: requires ESP32-P4 with a separate SPI3 host");
#endif
}

} // namespace dentaku::sd_diagnostics

#endif // defined(ARDUINO)
