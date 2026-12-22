#pragma once
#include <cstdint>

struct TouchReading {
    int x = 0, y = 0, z1 = 0, z2 = 0;
    int pressure() const {
        return z1 + 4095 - z2;
    }
    bool hasPressure() const {
        return z1 > 0 && z1 < 4095 && z2 > 0 && z2 < 4095 && pressure() >= 200;
    }
    bool pressed() const {
        // A floating or stuck MISO line often reads all zeroes or all ones.
        return x > 0 && x < 4095 && y > 0 && y < 4095 && hasPressure();
    }
};
class TouchDebounce {
  public:
    bool update(bool sample) {
        if (sample == state_)
            count_ = 0;
        else if (++count_ >= 3) {
            state_ = sample;
            count_ = 0;
        }
        return state_;
    }
    void reset() {
        state_ = false;
        count_ = 0;
    }

  private:
    bool state_ = false;
    unsigned count_ = 0;
};

// IRQ starts a burst. Pressure/debounce keep it alive until a confirmed release.
// Unsigned subtraction remains correct across the millis() rollover.
class TouchSchedule {
  public:
    static constexpr std::uint32_t activeMs = 16;
    static constexpr std::uint32_t idleMs = 1000;
    bool ready(std::uint32_t now, bool interrupt, bool continuous) {
        pending_ = pending_ || interrupt;
        const auto elapsed = now - lastRead_;
        if (elapsed < activeMs)
            return false;
        if (!continuous && !tracking_ && !pending_ && elapsed < idleMs)
            return false;
        pending_ = false;
        lastRead_ = now;
        return true;
    }
    void sampled(bool contact, bool debounced) {
        tracking_ = contact || debounced;
    }

  private:
    std::uint32_t lastRead_ = 0;
    bool tracking_ = false;
    bool pending_ = false;
};
