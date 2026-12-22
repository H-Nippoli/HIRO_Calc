#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>

namespace dentaku::battery::debug {

struct Sample {
    std::uint32_t uptimeMs = 0, sampleAgeMs = 0;
    std::int64_t utcSeconds = 0;
    std::int16_t offsetMinutes = 0, currentMa = 0, powerMw = 0;
    std::uint16_t voltageMv = 0, temperatureDeciKelvin = 0, soc = 0, remainingMah = 0, fullMah = 0,
                  gaugeFlags = 0;
    std::uint8_t stat0 = 0, stat1 = 0, faults = 0;
    bool gaugeValid = false, chargerValid = false, present = false, socReady = false,
         profileVerified = false, flowVerified = false;
    bool chargingEnabled = false, chargeRequested = false, fullHold = false, configValid = false,
         chargingDisabled = false;
    std::uint16_t inputLimitMa = 0, chargeSetpointMa = 0, actualCurrentMa = 0, actualVoltageMv = 0;
    std::uint32_t safetyReasons = 0, busyReads = 0, failedReads = 0;
};

inline bool validChargeCurrent(unsigned ma) {
    return ma == 50 || ma == 100 || ma == 150 || ma == 200 || ma == 250 || ma == 300;
}

// Advisory software gate only. Hardware and the normal battery interlock remain authoritative.
inline bool mayEnableCharging(const Sample &s) {
    return s.gaugeValid && s.present && s.sampleAgeMs <= 3000 && s.profileVerified &&
           s.flowVerified && s.chargerValid && s.safetyReasons == 0 && !(s.stat1 & 0x9cu) &&
           !(s.faults & 0x85u) && !(s.gaugeFlags & 0xc000u) && s.temperatureDeciKelvin >= 2732 &&
           s.temperatureDeciKelvin <= 3132 && s.voltageMv >= 3000 && s.voltageMv <= 4200;
}

class Logger {
  public:
    static constexpr std::size_t capacity = 120;
    void setEnabled(bool value) {
        enabled_ = value;
    }
    bool enabled() const {
        return enabled_;
    }
    bool due(std::uint32_t nowMs) const {
        return enabled_ &&
               (!hasCapture_ || static_cast<std::uint32_t>(nowMs - lastCaptureMs_) >= 1000u);
    }
    bool capture(const Sample &sample) {
        if (!enabled_)
            return false;
        if (hasCapture_ && static_cast<std::uint32_t>(sample.uptimeMs - lastCaptureMs_) < 1000u)
            return false;
        samples_[next_] = sample;
        next_ = (next_ + 1) % capacity;
        if (size_ < capacity)
            ++size_;
        else
            ++overwritten_;
        hasCapture_ = true;
        lastCaptureMs_ = sample.uptimeMs;
        return true;
    }
    std::size_t size() const {
        return size_;
    }
    std::uint64_t overwritten() const {
        return overwritten_;
    }
    const Sample *newest(std::size_t age) const {
        if (age >= size_)
            return nullptr;
        const auto index = (next_ + capacity - 1 - age) % capacity;
        return &samples_[index];
    }
    void clear() {
        samples_ = {};
        next_ = size_ = 0;
        overwritten_ = 0;
        hasCapture_ = false;
        lastCaptureMs_ = 0;
    }
    static constexpr const char *csvHeader() {
        return "uptime_ms,sample_age_ms,utc_seconds,offset_minutes,current_ma,power_mw,voltage_mv,temperature_dk,soc,remaining_mah,full_mah,gauge_flags,stat0,stat1,faults,gauge_valid,charger_valid,present,soc_ready,profile_verified,flow_verified,charging_enabled,charge_requested,full_hold,input_limit_ma,charge_setpoint_ma,config_valid,actual_current_ma,actual_voltage_mv,charging_disabled,safety_reasons,busy_reads,failed_reads";
    }
    static std::string csvRow(const Sample &s) {
        char buf[512];
        const int n = std::snprintf(
            buf, sizeof(buf),
            "%u,%u,%lld,%d,%d,%d,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u",
            static_cast<unsigned>(s.uptimeMs), static_cast<unsigned>(s.sampleAgeMs),
            static_cast<long long>(s.utcSeconds), static_cast<int>(s.offsetMinutes),
            static_cast<int>(s.currentMa), static_cast<int>(s.powerMw),
            static_cast<unsigned>(s.voltageMv), static_cast<unsigned>(s.temperatureDeciKelvin),
            static_cast<unsigned>(s.soc), static_cast<unsigned>(s.remainingMah),
            static_cast<unsigned>(s.fullMah), static_cast<unsigned>(s.gaugeFlags),
            static_cast<unsigned>(s.stat0), static_cast<unsigned>(s.stat1),
            static_cast<unsigned>(s.faults), s.gaugeValid ? 1u : 0u, s.chargerValid ? 1u : 0u,
            s.present ? 1u : 0u, s.socReady ? 1u : 0u, s.profileVerified ? 1u : 0u,
            s.flowVerified ? 1u : 0u, s.chargingEnabled ? 1u : 0u, s.chargeRequested ? 1u : 0u,
            s.fullHold ? 1u : 0u, static_cast<unsigned>(s.inputLimitMa),
            static_cast<unsigned>(s.chargeSetpointMa), s.configValid ? 1u : 0u,
            static_cast<unsigned>(s.actualCurrentMa), static_cast<unsigned>(s.actualVoltageMv),
            s.chargingDisabled ? 1u : 0u, static_cast<unsigned>(s.safetyReasons),
            static_cast<unsigned>(s.busyReads), static_cast<unsigned>(s.failedReads));
        if (n < 0)
            return {};
        return std::string(buf, static_cast<std::size_t>(n) < sizeof(buf)
                                    ? static_cast<std::size_t>(n)
                                    : sizeof(buf) - 1);
    }

  private:
    std::array<Sample, capacity> samples_{};
    std::size_t next_ = 0, size_ = 0;
    std::uint64_t overwritten_ = 0;
    std::uint32_t lastCaptureMs_ = 0;
    bool enabled_ = false, hasCapture_ = false;
};

} // namespace dentaku::battery::debug
