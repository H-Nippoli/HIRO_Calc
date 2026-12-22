#pragma once

#if defined(ARDUINO) && CONFIG_IDF_TARGET_ESP32P4 && DENTAKU_USB_DEV_REBOOT

#include "dentaku_pins.hpp"
#include "sd_gpio_protocol.hpp"
#include <Arduino.h>
#include <driver/gpio.h>

namespace dentaku::sd_diagnostics {

// Prototype-only native SD command probe, independent of SDMMC and SPI.
// Call only with both peripheral drivers released and no mounted external SD.
// It sends only CMD0/CMD8/CMD55: no block write, erase, or filesystem operation.
class NativeGpioProbe {
  public:
    explicit NativeGpioProbe(unsigned halfPeriodUs = 2) : halfUs_(halfPeriodUs) {
        for (const auto pin : pins_) {
            gpio_reset_pin(pin);
            gpio_set_direction(pin, GPIO_MODE_INPUT);
            gpio_pulldown_dis(pin);
            if (pin != clk_)
                gpio_pullup_en(pin);
            else
                gpio_pullup_dis(pin);
        }
        gpio_set_level(clk_, 0);
        gpio_set_direction(clk_, GPIO_MODE_INPUT_OUTPUT);
    }
    ~NativeGpioProbe() {
        // Leave no active output, particularly no DAT3/CS assertion. A later
        // SDK mount will configure its own matrix routes and directions.
        for (const auto pin : pins_) {
            gpio_reset_pin(pin);
            gpio_set_direction(pin, GPIO_MODE_INPUT);
            gpio_pulldown_dis(pin);
            if (pin != clk_)
                gpio_pullup_en(pin);
            else
                gpio_pullup_dis(pin);
        }
    }
    NativeGpioProbe(const NativeGpioProbe &) = delete;
    NativeGpioProbe &operator=(const NativeGpioProbe &) = delete;

    bool clockRead(gpio_num_t sample = gpio_num_t(board::sdCommand)) {
        gpio_set_level(clk_, 0);
        delayMicroseconds(halfUs_);
        gpio_set_level(clk_, 1);
        delayMicroseconds(halfUs_);
        const bool bit = gpio_get_level(sample) != 0;
        gpio_set_level(clk_, 0);
        ++clocks;
        return bit;
    }
    void idle(unsigned count) {
        while (count--)
            clockRead();
    }

    // One clock edge, five inputs. Never clock separately for each candidate
    // response line: doing that would compare different bits of the reply.
    unsigned clockReadNativeLines() {
        gpio_set_level(clk_, 0);
        delayMicroseconds(halfUs_);
        gpio_set_level(clk_, 1);
        delayMicroseconds(halfUs_);
        const gpio_num_t inputs[]{cmd_, gpio_num_t(board::sdD0), gpio_num_t(board::sdD1),
                                  gpio_num_t(board::sdD2), gpio_num_t(board::sdD3)};
        unsigned mask = 0;
        for (unsigned i = 0; i < 5; ++i)
            if (gpio_get_level(inputs[i]))
                mask |= 1u << i;
        gpio_set_level(clk_, 0);
        ++clocks;
        return mask;
    }

    void selectSpi(bool selected) {
        const auto cs = gpio_num_t(board::sdD3);
        gpio_set_level(cs, selected ? 0 : 1);
        gpio_set_direction(cs, GPIO_MODE_INPUT_OUTPUT);
    }
    // Use only after CMD0, which has no native reply, or after SPI was
    // positively identified. CMD8-only mode queries must leave CMD released.
    void driveSpiIdle() {
        gpio_set_level(cmd_, 1);
        gpio_set_direction(cmd_, GPIO_MODE_INPUT_OUTPUT);
    }
    std::uint8_t readSpiByte() {
        std::uint8_t byte = 0;
        for (unsigned i = 0; i < 8; ++i)
            byte = std::uint8_t((byte << 1u) | unsigned(clockRead(gpio_num_t(board::sdD0))));
        return byte;
    }

    unsigned checkPads() {
        unsigned failures = 0;
        // Clock tests are idle clocks with CMD released high. A previous
        // response has already been clocked out by the 80-clock preamble.
        for (unsigned level : {0u, 1u, 0u, 1u, 0u}) {
            gpio_set_level(clk_, level);
            delayMicroseconds(10);
            const auto actual = unsigned(gpio_get_level(clk_));
            clockPadLevels = (clockPadLevels << 1u) | actual;
            if (actual != level)
                ++failures;
        }
        gpio_set_level(cmd_, 1);
        gpio_set_direction(cmd_, GPIO_MODE_INPUT_OUTPUT);
        for (unsigned level : {1u, 0u, 1u, 0u, 1u}) {
            gpio_set_level(cmd_, level);
            delayMicroseconds(10);
            const auto actual = unsigned(gpio_get_level(cmd_));
            commandPadLevels = (commandPadLevels << 1u) | actual;
            if (actual != level)
                ++failures;
        }
        gpio_set_direction(cmd_, GPIO_MODE_INPUT);
        return failures;
    }

    void send(std::uint8_t command, std::uint32_t argument) {
        const auto frame = commandFrame(command, argument);
        gpio_set_level(cmd_, 1);
        gpio_set_direction(cmd_, GPIO_MODE_INPUT_OUTPUT);
        for (const auto byte : frame) {
            for (unsigned bit = 0; bit < 8; ++bit) {
                const int level = (byte >> (7u - bit)) & 1u;
                gpio_set_level(cmd_, level);
                gpio_set_level(clk_, 0);
                delayMicroseconds(halfUs_);
                gpio_set_level(clk_, 1);
                delayMicroseconds(halfUs_);
                if (gpio_get_level(cmd_) != level)
                    ++txErrors;
                gpio_set_level(clk_, 0);
                ++clocks;
            }
        }
        // Release immediately after the command end bit, before any response
        // clocks. Never drive CMD while the card is responding.
        gpio_set_direction(cmd_, GPIO_MODE_INPUT);
    }
    NativeResponse response() {
        return readNativeResponse([this] { return clockRead(); });
    }
    unsigned clocks = 0, txErrors = 0, clockPadLevels = 0, commandPadLevels = 0;

  private:
    const unsigned halfUs_;
    static constexpr auto clk_ = gpio_num_t(board::sdClock);
    static constexpr auto cmd_ = gpio_num_t(board::sdCommand);
    const gpio_num_t pins_[6]{clk_,
                              cmd_,
                              gpio_num_t(board::sdD0),
                              gpio_num_t(board::sdD1),
                              gpio_num_t(board::sdD2),
                              gpio_num_t(board::sdD3)};
};

template <class Console> void probeSdNativeGpio(Console &console) {
    NativeGpioProbe bus;
    // No powered-off card may be touched; the caller checks detect first.
    // Leave DAT3 pulled high throughout CMD0 to request native SD mode.
    const auto started = micros();
    bus.idle(80);
    const auto preambleUs = std::uint32_t(micros() - started);
    const auto idleCmd = gpio_get_level(gpio_num_t(board::sdCommand));
    const auto idleDat3 = gpio_get_level(gpio_num_t(board::sdD3));
    console.printf(
        "SD_GPIO_PROBE begin cmd_idle=%d dat3_idle=%d preamble_clocks=80 preamble_us=%u\n", idleCmd,
        idleDat3, unsigned(preambleUs));
    if (!idleCmd || !idleDat3) {
        console.println("SD_GPIO_PROBE done aborted=idle_line_low valid_cmd8=0");
        return;
    }
    const auto padErrors = bus.checkPads();
    console.printf(
        "SD_GPIO_PROBE pads errors=%u clk_levels=0x%02x cmd_levels=0x%02x expected=0x0a,0x15\n",
        padErrors, bus.clockPadLevels, bus.commandPadLevels);
    if (padErrors) {
        console.println("SD_GPIO_PROBE done aborted=pad_readback valid_cmd8=0");
        return;
    }
    unsigned validCmd8 = 0, receivedCmd8 = 0;
    auto print = [&](unsigned command, std::uint32_t argument, const NativeResponse &r) {
        const bool valid = validateNativeResponse(r, std::uint8_t(command));
        console.printf(
            "SD_GPIO_CMD cmd=%u arg=0x%08x received=%u valid=%u wait_clocks=%u response=", command,
            unsigned(argument), unsigned(r.received), unsigned(valid), r.waitClocks);
        for (const auto byte : r.bytes)
            console.printf("%02x", unsigned(byte));
        console.printf(" payload=0x%08x\n", unsigned(responsePayload(r)));
        return valid;
    };
    // Two independent echo patterns distinguish a valid card reply from a
    // stuck input, captured host output, or stale response.
    for (const std::uint32_t argument : {0x1aau, 0x155u}) {
        bus.send(0, 0);
        bus.idle(16);
        bus.send(8, argument);
        const auto response = bus.response();
        if (response.received)
            ++receivedCmd8;
        if (print(8, argument, response) && responsePayload(response) == argument)
            ++validCmd8;
        bus.idle(8);
        bus.send(55, 0);
        print(55, 0, bus.response());
        bus.idle(8);
    }
    console.printf(
        "SD_GPIO_PROBE done valid_cmd8=%u received_cmd8=%u pad_errors=%u tx_errors=%u clocks=%u\n",
        validCmd8, receivedCmd8, padErrors, bus.txErrors, bus.clocks);
}

// Read-only discriminator after DC voltage/continuity tests. Slow profiles
// are diagnostic, not a new production bus speed or a signal-integrity proof.
// DAT0..3 remain inputs throughout; only CMD and CLK are driven. A valid R7
// on a data line is reported as unexpected, never accepted as an SD mount.
template <class Console> void probeSdNativeSweep(Console &console) {
    console.println("SD_NATIVE_SWEEP begin data_write=0 mode_switch=0 order=CMD,D0,D1,D2,D3");
    unsigned cmdEchoes = 0, otherEchoes = 0, totalTxErrors = 0;
    const char *names[]{"CMD", "D0", "D1", "D2", "D3"};
    for (const unsigned halfUs : {2u, 10u, 50u, 250u}) {
        NativeGpioProbe bus(halfUs);
        delay(2);
        const auto started = micros();
        bus.idle(80);
        const auto preambleUs = std::uint32_t(micros() - started);
        console.printf("SD_NATIVE_SWEEP timing half_us=%u preamble_us=%u clocks=80\n", halfUs,
                       unsigned(preambleUs));
        for (const std::uint32_t argument : {0x1aau, 0x155u}) {
            bus.send(0, 0);
            // Keep providing clocks during reset settling. This also provides
            // a long released-high CMD interval before the next start bit.
            bus.idle(80);
            delay(2);
            bus.send(8, argument);
            const auto replies =
                readNativeResponses<5>([&bus] { return bus.clockReadNativeLines(); });
            for (unsigned channel = 0; channel < replies.size(); ++channel) {
                const auto &reply = replies[channel];
                const bool valid =
                    validateNativeResponse(reply, 8) && responsePayload(reply) == argument;
                if (valid) {
                    if (channel == 0)
                        ++cmdEchoes;
                    else
                        ++otherEchoes;
                }
                console.printf(
                    "SD_NATIVE_SWEEP_REPLY half_us=%u arg=0x%08x line=%s received=%u valid=%u wait_clocks=%u payload=0x%08x\n",
                    halfUs, unsigned(argument), names[channel], unsigned(reply.received),
                    unsigned(valid), reply.waitClocks, unsigned(responsePayload(reply)));
            }
            bus.idle(8);
        }
        totalTxErrors += bus.txErrors;
    }
    console.printf("SD_NATIVE_SWEEP done cmd_echoes=%u unexpected_echoes=%u tx_errors=%u\n",
                   cmdEchoes, otherEchoes, totalTxErrors);
}

// Query only: no CMD0 with CS low, so this cannot select SPI mode. A valid
// echo detects a card already left in SPI mode by a previous initialization.
// No reply does not distinguish native mode from a broken communication path.
template <class Console> void probeSdSpiGpioEcho(Console &console) {
    NativeGpioProbe bus;
    bus.selectSpi(false);
    bus.idle(80);
    console.println("SD_SPI_GPIO begin query_only=1 mode_switch=0");
    unsigned validCount = 0;
    for (const std::uint32_t argument : {0x1aau, 0x155u}) {
        bus.selectSpi(true);
        bus.send(8, argument);
        const auto response = readSpiEchoResponse([&bus] { return bus.readSpiByte(); });
        const bool valid = validateSpiEchoResponse(response, argument);
        if (valid)
            ++validCount;
        bus.selectSpi(false);
        bus.idle(8);
        console.printf(
            "SD_SPI_GPIO_CMD cmd=8 arg=0x%08x received=%u status=0x%02x valid=%u wait_bytes=%u payload=",
            unsigned(argument), unsigned(response.received), unsigned(response.status),
            unsigned(valid), response.waitBytes);
        for (const auto byte : response.payload)
            console.printf("%02x", unsigned(byte));
        console.println();
    }
    console.printf("SD_SPI_GPIO done valid_cmd8=%u tx_errors=%u clocks=%u\n", validCount,
                   bus.txErrors, bus.clocks);
}

// Independent SPI entry test. Unlike the echo-only query this sends CMD0
// with CS low and may leave the card in SPI mode until its power is cycled.
// No data commands, filesystem mount, block write, or erase are issued.
template <class Console> void probeSdSpiGpioInit(Console &console) {
    console.println("SD_SPI_GPIO_INIT begin mode_switch=1 power_cycle_before_native_retry=1");
    unsigned idleReplies = 0, validEchoes = 0, totalTxErrors = 0;
    for (const unsigned halfPeriodUs : {2u, 5u, 10u}) {
        NativeGpioProbe bus(halfPeriodUs);
        bus.selectSpi(false);
        bus.driveSpiIdle();
        delay(10);
        const auto started = micros();
        bus.idle(80);
        console.printf("SD_SPI_GPIO_INIT timing half_us=%u preamble_us=%u clocks=80\n",
                       halfPeriodUs, unsigned(micros() - started));
        bool idle = false;
        // Two CMD0 attempts match the SDK's entry sequence; some cards need
        // the first to reset and the second to select SPI mode.
        for (unsigned attempt = 0; attempt < 2; ++attempt) {
            bus.selectSpi(true);
            bus.send(0, 0);
            bus.driveSpiIdle();
            const auto response = readSpiStatusResponse([&bus] { return bus.readSpiByte(); });
            bus.selectSpi(false);
            bus.idle(8);
            const bool accepted = response.received && response.status == 0x01;
            if (accepted) {
                idle = true;
                ++idleReplies;
            }
            console.printf(
                "SD_SPI_GPIO_INIT_CMD half_us=%u cmd=0 attempt=%u received=%u status=0x%02x idle=%u wait_bytes=%u\n",
                halfPeriodUs, attempt + 1, unsigned(response.received), unsigned(response.status),
                unsigned(accepted), response.waitBytes);
            delay(20);
        }
        if (idle) {
            for (const std::uint32_t argument : {0x1aau, 0x155u}) {
                bus.selectSpi(true);
                bus.send(8, argument);
                bus.driveSpiIdle();
                const auto response = readSpiEchoResponse([&bus] { return bus.readSpiByte(); });
                bus.selectSpi(false);
                bus.idle(8);
                const bool valid = validateSpiEchoResponse(response, argument);
                if (valid)
                    ++validEchoes;
                console.printf(
                    "SD_SPI_GPIO_INIT_CMD half_us=%u cmd=8 arg=0x%08x received=%u status=0x%02x valid=%u payload=",
                    halfPeriodUs, unsigned(argument), unsigned(response.received),
                    unsigned(response.status), unsigned(valid));
                for (const auto byte : response.payload)
                    console.printf("%02x", unsigned(byte));
                console.println();
            }
        }
        totalTxErrors += bus.txErrors;
    }
    console.printf("SD_SPI_GPIO_INIT done idle_replies=%u valid_echoes=%u tx_errors=%u\n",
                   idleReplies, validEchoes, totalTxErrors);
}

// Slow, bounded host-output levels for a multimeter at the socket. Only CLK
// and CMD are tested; DAT0/1/2 remain inputs. DAT3/CS is held high. All outputs
// are released by NativeGpioProbe even if the display callback throws.
template <class Console, class ShowStage>
void probeSdSignalVoltage(Console &console, ShowStage showStage) {
    NativeGpioProbe bus;
    bus.selectSpi(false);
    bus.idle(80);
    const auto clk = gpio_num_t(board::sdClock);
    const auto cmd = gpio_num_t(board::sdCommand);
    console.println("SD_VOLTAGE begin seconds=40 data_write=0");
    for (unsigned role = 0; role < 2; ++role) {
        const auto target = role == 0 ? clk : cmd;
        const char *name = role == 0 ? "CLK" : "CMD";
        const unsigned socketPin = role == 0 ? 5u : 3u;
        for (const bool high : {false, true}) {
            gpio_set_level(clk, 0);
            gpio_set_direction(cmd, GPIO_MODE_INPUT);
            gpio_set_level(target, high ? 1 : 0);
            gpio_set_direction(target, GPIO_MODE_INPUT_OUTPUT);
            console.printf("SD_VOLTAGE stage role=%s gpio=%d socket_pin=%u high=%u\n", name,
                           int(target), socketPin, unsigned(high));
            for (unsigned remaining = 10; remaining > 0; --remaining) {
                showStage(name, int(target), socketPin, high, remaining);
                delay(1000);
            }
            console.printf("SD_VOLTAGE readback role=%s high=%u actual=%d\n", name, unsigned(high),
                           gpio_get_level(target));
        }
    }
    console.println("SD_VOLTAGE done");
}

} // namespace dentaku::sd_diagnostics
#endif
