#pragma once

#include <cmath>
#include <cstdint>

// Host and firmware shared battery endurance accounting. Current is positive
// while discharging. All integrations use only intervals between fresh samples.
namespace dentaku::battery::energy {

struct Sample {
    std::uint32_t uptimeMs = 0;
    std::uint32_t sequence = 0;
    std::uint32_t ageMs = 0;
    double voltageMv = 0.0;
    double currentMa = 0.0;
    double gaugeAveragePowerMw = 0.0;
    double temperatureK = 0.0;
    bool valid = false;
    bool vinPresent = false;
    bool gaugePowerValid = false;
    bool temperatureValid = false;
};

struct Result {
    bool valid = true;
    bool phaseInvalidVin = false;
    std::uint64_t acceptedCoverageMs = 0;
    std::uint64_t observedElapsedMs = 0;
    std::uint64_t gapMs = 0;
    std::uint32_t gapCount = 0;
    std::uint32_t duplicateCount = 0;
    std::uint32_t outOfOrderCount = 0;
    std::uint32_t invalidCount = 0;
    std::uint32_t staleCount = 0;
    std::uint32_t usbCount = 0;
    double netMwh = 0.0;
    double averagePowerMw = 0.0;
    double drawnMwh = 0.0;
    double recoveredMwh = 0.0;
    double netMah = 0.0;
    double meanCurrentMa = 0.0;
    double meanVoltageMv = 0.0;
    double gaugePowerCoverageMs = 0.0;
    double gaugeNetMwh = 0.0;
    double meanGaugePowerMw = 0.0;
    double temperatureCoverageMs = 0.0;
    double meanTemperatureK = 0.0;
};

class Accumulator {
  public:
    explicit Accumulator(std::uint32_t maxGapMs = 5000, std::uint32_t maxAgeMs = 5000)
        : maxGapMs_(maxGapMs), maxAgeMs_(maxAgeMs) {}

    void add(const Sample &s) {
        const bool hasPrevious = haveSeen_;
        std::uint32_t dt = 0;
        bool timeForward = false;
        if (hasPrevious) {
            dt = static_cast<std::uint32_t>(s.uptimeMs - lastSeenMs_); // millis wrap-safe
            timeForward = dt != 0 && dt < 0x80000000u;
            if (!timeForward) {
                if (dt == 0)
                    ++result_.duplicateCount;
                else
                    ++result_.outOfOrderCount;
                breakAnchor();
                return;
            }
            result_.observedElapsedMs += dt;
        }

        if (haveSeen_ && !sequenceNewer(s.sequence, lastSequence_)) {
            if (s.sequence == lastSequence_)
                ++result_.duplicateCount;
            else
                ++result_.outOfOrderCount;
            result_.gapMs += dt;
            ++result_.gapCount;
            // Keep the last accepted sequence as authority. Advance time so
            // the next valid reading cannot bridge this dropped interval.
            lastSeenMs_ = s.uptimeMs;
            breakAnchor();
            return;
        }

        lastSeenMs_ = s.uptimeMs;
        lastSequence_ = s.sequence;
        haveSeen_ = true;

        if (s.vinPresent) {
            result_.valid = false;
            result_.phaseInvalidVin = true;
            ++result_.usbCount;
            if (hasPrevious) {
                result_.gapMs += dt;
                ++result_.gapCount;
            }
            breakAnchor();
            return;
        }
        if (!s.valid || !std::isfinite(s.voltageMv) || !std::isfinite(s.currentMa) ||
            s.voltageMv < 2500.0 || s.voltageMv > 5000.0 || s.currentMa < -10000.0 ||
            s.currentMa > 10000.0) {
            ++result_.invalidCount;
            if (hasPrevious) {
                result_.gapMs += dt;
                ++result_.gapCount;
            }
            breakAnchor();
            return;
        }
        if (s.ageMs > maxAgeMs_) {
            ++result_.staleCount;
            if (hasPrevious) {
                result_.gapMs += dt;
                ++result_.gapCount;
            }
            breakAnchor();
            return;
        }

        if (!anchor_) {
            anchor(s);
            return;
        }
        if (dt > maxGapMs_) {
            result_.gapMs += dt;
            ++result_.gapCount;
            anchor(s);
            return;
        }

        integrate(s, dt);
        anchor(s);
    }

    Result result() const {
        Result out = result_;
        if (out.acceptedCoverageMs) {
            const long double coverage = out.acceptedCoverageMs;
            out.netMwh = static_cast<double>(netEnergyMwMs_ / 3600000.0L);
            out.averagePowerMw = static_cast<double>(netEnergyMwMs_ / coverage);
            out.drawnMwh = static_cast<double>(drawnEnergyMwMs_ / 3600000.0L);
            out.recoveredMwh = static_cast<double>(recoveredEnergyMwMs_ / 3600000.0L);
            out.netMah = static_cast<double>(netChargeMaMs_ / 3600000.0L);
            out.meanCurrentMa = static_cast<double>(currentMaMs_ / coverage);
            out.meanVoltageMv = static_cast<double>(voltageMvMs_ / coverage);
        }
        if (gaugeCoverageMs_ > 0) {
            out.gaugePowerCoverageMs = static_cast<double>(gaugeCoverageMs_);
            out.gaugeNetMwh = static_cast<double>(gaugeEnergyMwMs_ / 3600000.0L);
            out.meanGaugePowerMw = static_cast<double>(gaugeEnergyMwMs_ / gaugeCoverageMs_);
        }
        if (temperatureCoverageMs_ > 0) {
            out.temperatureCoverageMs = static_cast<double>(temperatureCoverageMs_);
            out.meanTemperatureK = static_cast<double>(temperatureKMs_ / temperatureCoverageMs_);
        }
        return out;
    }

  private:
    static bool sequenceNewer(std::uint32_t value, std::uint32_t previous) {
        const std::uint32_t delta = value - previous;
        return delta != 0 && delta < 0x80000000u;
    }
    void breakAnchor() {
        anchor_ = false;
    }
    void anchor(const Sample &s) {
        previous_ = s;
        anchor_ = true;
    }
    static void addSignedEnergy(long double power0, long double power1, std::uint32_t dt,
                                long double &net, long double &drawn, long double &recovered) {
        const long double total = (power0 + power1) * 0.5L * dt;
        net += total;
        if (power0 >= 0 && power1 >= 0)
            drawn += total;
        else if (power0 <= 0 && power1 <= 0)
            recovered += -total;
        else {
            const long double fraction =
                std::fabs(power0) / (std::fabs(power0) + std::fabs(power1));
            if (power0 > 0)
                drawn += power0 * fraction * dt * 0.5L;
            else
                recovered += (-power0) * fraction * dt * 0.5L;
            if (power1 > 0)
                drawn += power1 * (1.0L - fraction) * dt * 0.5L;
            else
                recovered += (-power1) * (1.0L - fraction) * dt * 0.5L;
        }
    }
    void integrate(const Sample &s, std::uint32_t dt) {
        const long double p0 =
            static_cast<long double>(previous_.voltageMv) * previous_.currentMa / 1000.0L;
        const long double p1 = static_cast<long double>(s.voltageMv) * s.currentMa / 1000.0L;
        addSignedEnergy(p0, p1, dt, netEnergyMwMs_, drawnEnergyMwMs_, recoveredEnergyMwMs_);
        netChargeMaMs_ += (previous_.currentMa + s.currentMa) * 0.5L * dt;
        currentMaMs_ += (previous_.currentMa + s.currentMa) * 0.5L * dt;
        voltageMvMs_ += (previous_.voltageMv + s.voltageMv) * 0.5L * dt;
        result_.acceptedCoverageMs += dt;
        if (previous_.gaugePowerValid && s.gaugePowerValid &&
            std::isfinite(previous_.gaugeAveragePowerMw) && std::isfinite(s.gaugeAveragePowerMw)) {
            gaugeEnergyMwMs_ += (previous_.gaugeAveragePowerMw + s.gaugeAveragePowerMw) * 0.5L * dt;
            gaugeCoverageMs_ += dt;
        }
        if (previous_.temperatureValid && s.temperatureValid &&
            std::isfinite(previous_.temperatureK) && std::isfinite(s.temperatureK) &&
            previous_.temperatureK >= 150.0 && previous_.temperatureK <= 450.0 &&
            s.temperatureK >= 150.0 && s.temperatureK <= 450.0) {
            temperatureKMs_ += (previous_.temperatureK + s.temperatureK) * 0.5L * dt;
            temperatureCoverageMs_ += dt;
        }
    }

    std::uint32_t maxGapMs_, maxAgeMs_, lastSeenMs_ = 0, lastSequence_ = 0;
    bool haveSeen_ = false, anchor_ = false;
    Sample previous_{};
    Result result_{};
    long double netEnergyMwMs_ = 0, drawnEnergyMwMs_ = 0, recoveredEnergyMwMs_ = 0;
    long double netChargeMaMs_ = 0, currentMaMs_ = 0, voltageMvMs_ = 0;
    long double gaugeEnergyMwMs_ = 0, gaugeCoverageMs_ = 0;
    long double temperatureKMs_ = 0, temperatureCoverageMs_ = 0;
};

} // namespace dentaku::battery::energy
