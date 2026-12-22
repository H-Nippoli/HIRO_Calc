#pragma once

#include <cstdint>
#include "register_bus.hpp"

namespace dentaku::battery {

constexpr std::uint32_t gaugeRetryMs = 500;
// Leave time for two paced retries before the independent 3 s freshness limit.
constexpr std::uint32_t gaugePollMs = 1750;
constexpr std::uint32_t gaugeMaxAgeMs = 3000;

static_assert(gaugePollMs + 2 * gaugeRetryMs < gaugeMaxAgeMs);

class GaugeReadHealth {
  public:
    static constexpr unsigned limit = 3;
    void success() {
        misses_ = 0;
    }
    void failure(i2c::RegisterBusError error) {
        using E = i2c::RegisterBusError;
        // Lock contention never attempted a transfer. A bad device ID or
        // invalid local request is not a missing response either.
        if ((error == E::Transmit || error == E::ShortRead || error == E::EmptyRead) &&
            misses_ < limit)
            ++misses_;
    }
    unsigned misses() const {
        return misses_;
    }
    bool lost() const {
        return misses_ >= limit;
    }
    bool retry(i2c::RegisterBusError error) const {
        return error == i2c::RegisterBusError::LockBusy ||
               (!lost() && misses_ && error != i2c::RegisterBusError::None &&
                error != i2c::RegisterBusError::InvalidLength);
    }

  private:
    unsigned misses_ = 0;
};

inline bool canDeferGaugeRead(i2c::RegisterBusError error, bool hasPreviousSample,
                              std::uint32_t ageMs) {
    return error == i2c::RegisterBusError::LockBusy && hasPreviousSample && ageMs < gaugeMaxAgeMs;
}

struct ProbeSafetyInput {
    bool gaugeAvailable = false;
    bool chargerStatusValid = false;
    bool chargerReady = false;
    std::uint8_t controllerFaults = 0;
    std::uint8_t controllerStatus = 0;
    std::uint16_t voltageMv = 0;
    std::uint16_t temperatureDeciKelvin = 0;
    std::uint16_t gaugeFlags = 0;
};

inline std::uint32_t probeFaultMask(const ProbeSafetyInput &input) {
    std::uint32_t faults = 0;
    if (!input.gaugeAvailable)
        faults |= 1u;
    if (!input.chargerStatusValid)
        faults |= 2u;
    if (!input.chargerReady)
        faults |= 4u;
    if (input.controllerFaults & 0x8fu)
        faults |= 8u;
    if (input.controllerStatus & 0xdcu)
        faults |= 16u;
    if (input.gaugeAvailable) {
        if (input.voltageMv < 2800)
            faults |= 32u;
        if (input.voltageMv > 4220)
            faults |= 64u;
        if (input.temperatureDeciKelvin < 2731 || input.temperatureDeciKelvin > 3181)
            faults |= 128u;
        if (input.gaugeFlags & 0xc000u)
            faults |= 256u;
    }
    return faults;
}

} // namespace dentaku::battery
