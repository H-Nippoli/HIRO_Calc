#pragma once

#include <cstdint>

#if defined(ARDUINO)
#include <Arduino.h>
#endif

namespace dentaku::platform {
namespace backlight_detail {
constexpr unsigned minimumLevel = 1;
constexpr unsigned maximumLevel = 10;
constexpr unsigned frequencyHz = 20000;
constexpr unsigned resolutionBits = 8;

constexpr unsigned clampLevel(unsigned level) {
    return level < minimumLevel ? minimumLevel : level > maximumLevel ? maximumLevel : level;
}

// Round 255 * level / 10 to the nearest 8-bit duty value.
constexpr unsigned dutyForLevel(unsigned level) {
    return (255u * clampLevel(level) + 5u) / 10u;
}

// Battery-only limits are temporary. Never brighten a dimmer user setting.
constexpr unsigned activityLevel(unsigned saved, bool batteryOnly, bool inhibited,
                                 bool idleGif, std::uint32_t inactiveMs) {
    const unsigned normal = clampLevel(saved);
    if (!batteryOnly || inhibited)
        return normal;
    if (idleGif)
        return minimumLevel;
    return inactiveMs >= 60000u && normal > 3 ? 3 : normal;
}

constexpr bool validPin(int pin) {
    return pin >= 0 && pin <= 255;
}
} // namespace backlight_detail

class PwmOutput {
  public:
    virtual ~PwmOutput() = default;
    virtual bool attach(int pin, unsigned frequency, unsigned resolution) = 0;
    virtual bool write(int pin, unsigned duty) = 0;
    virtual void detach(int pin) = 0;
    virtual void fallbackOn(int pin) {
        (void)pin;
    }
};

class NativePwmOutput final : public PwmOutput {
  public:
    bool attach(int pin, unsigned frequency, unsigned resolution) override {
#if defined(ARDUINO)
        return ledcAttach(static_cast<std::uint8_t>(pin), frequency,
                          static_cast<std::uint8_t>(resolution));
#else
        (void)pin;
        (void)frequency;
        (void)resolution;
        return false;
#endif
    }

    bool write(int pin, unsigned duty) override {
#if defined(ARDUINO)
        return ledcWrite(static_cast<std::uint8_t>(pin), duty);
#else
        (void)pin;
        (void)duty;
        return false;
#endif
    }

    void detach(int pin) override {
#if defined(ARDUINO)
        ledcDetach(static_cast<std::uint8_t>(pin));
#else
        (void)pin;
#endif
    }

    void fallbackOn(int pin) override {
#if defined(ARDUINO)
        // The module's LED input is active-high. Preload HIGH before enabling
        // the output, matching the application's previous fixed-on setup.
        digitalWrite(static_cast<std::uint8_t>(pin), HIGH);
        pinMode(static_cast<std::uint8_t>(pin), OUTPUT);
#else
        (void)pin;
#endif
    }
};

class Backlight {
  public:
    Backlight() : output_(&nativeOutput_) {}
    explicit Backlight(PwmOutput &output) : output_(&output) {}

    bool begin(int pin, unsigned level) {
        if (enabled_)
            output_->detach(pin_);
        enabled_ = false;
        pin_ = -1;
        if (!backlight_detail::validPin(pin))
            return false;

        const unsigned clamped = backlight_detail::clampLevel(level);
        if (!output_->attach(pin, backlight_detail::frequencyHz,
                             backlight_detail::resolutionBits)) {
            output_->fallbackOn(pin);
            return false;
        }
        if (!output_->write(pin, backlight_detail::dutyForLevel(clamped))) {
            output_->detach(pin);
            output_->fallbackOn(pin);
            return false;
        }

        pin_ = pin;
        level_ = clamped;
        enabled_ = true;
        return true;
    }

    bool setLevel(unsigned level) {
        if (!enabled_)
            return false;
        const unsigned clamped = backlight_detail::clampLevel(level);
        if (!output_->write(pin_, backlight_detail::dutyForLevel(clamped))) {
            output_->detach(pin_);
            output_->fallbackOn(pin_);
            enabled_ = false;
            pin_ = -1;
            return false;
        }
        level_ = clamped;
        return true;
    }

    bool turnOff() {
        return enabled_ && output_->write(pin_, 0);
    }

    bool enabled() const {
        return enabled_;
    }
    unsigned level() const {
        return level_;
    }

  private:
    inline static NativePwmOutput nativeOutput_{};
    PwmOutput *output_;
    int pin_ = -1;
    unsigned level_ = backlight_detail::maximumLevel;
    bool enabled_ = false;
};
} // namespace dentaku::platform
