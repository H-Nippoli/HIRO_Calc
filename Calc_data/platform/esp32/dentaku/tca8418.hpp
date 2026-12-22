#pragma once
#include <cstdint>

namespace dentaku::keypad {
struct Event {
    std::uint8_t key = 0;
    bool pressed = false;
};
enum class ReadResult { Empty, Event, IoError, Overflow };
inline constexpr Event decode(std::uint8_t raw) {
    const auto key = static_cast<std::uint8_t>(raw & 0x7f);
    // Seven scanned rows have ten event slots. Physical gaps are filtered by
    // the board keymap, rather than dropping populated ROW6/COL4..9.
    return {static_cast<std::uint8_t>(key >= 1 && key <= 70 ? key : 0), (raw & 0x80) != 0};
}

// Bus exposes bool read(reg, value) / bool write(reg, value). No ISR I2C calls.
// TI SCPS215G: 0x01..0x04, 0x1d..0x1f and overflow erratum section 8.6.4.
template <class Bus> class Tca8418 {
  public:
    explicit Tca8418(Bus &bus) : bus_(bus) {}
    bool begin() {
        ready_ = false;
        if (!bus_.write(0x01, 0))
            return false;
        // Fully define the device when MCU resets without resetting TCA.
        for (std::uint8_t reg = 0x17; reg <= 0x1c; ++reg)
            if (!bus_.write(reg, 0))
                return false;
        for (std::uint8_t reg = 0x20; reg <= 0x2e; ++reg)
            if (!bus_.write(reg, 0))
                return false;       // input, debounce, pull-up enabled
        if (!bus_.write(0x03, 0) || // keypad unlock
            !bus_.write(0x1d, 0x7f) || !bus_.write(0x1e, 0xff) || !bus_.write(0x1f, 0x03))
            return false;
        if (!discard() || !bus_.write(0x02, 0x1f))
            return false;
        // Bits 3 AND 5 are needed to report FIFO overflow (TI erratum).
        // No auto-increment: every FIFO pop reads KEY_EVENT_A (0x04) again.
        if (!bus_.write(0x01, 0x29))
            return false;
        std::uint8_t cfg = 0, rows = 0;
        ready_ = bus_.read(0x01, cfg) && cfg == 0x29 && bus_.read(0x1d, rows) && rows == 0x7f;
        return ready_;
    }
    ReadResult poll(Event &event) {
        event = {};
        std::uint8_t status = 0, count = 0, raw = 0;
        if (!ready_ || !bus_.read(0x02, status) || !bus_.read(0x03, count))
            return ReadResult::IoError;
        count &= 0x0f;
        if ((status & 0x08) || count > 10) {
            // Data was lost; discard ambiguous typing and notify the application.
            if (!discard() || !bus_.write(0x02, 0x1f))
                return ReadResult::IoError;
            return ReadResult::Overflow;
        }
        if (!count) {
            // W1C observed flags. INT_CFG=0 preserves INT if a new event arrives
            // between checking the count and this acknowledgement.
            if (status && !bus_.write(0x02, status & 0x1f))
                return ReadResult::IoError;
            return ReadResult::Empty;
        }
        if (!bus_.read(0x04, raw))
            return ReadResult::IoError;
        event = decode(raw);
        return ReadResult::Event;
    }

  private:
    bool discard() {
        for (unsigned i = 0; i < 10; ++i) {
            std::uint8_t raw = 0;
            if (!bus_.read(0x04, raw))
                return false;
        }
        return true;
    }
    Bus &bus_;
    bool ready_ = false;
};
} // namespace dentaku::keypad
