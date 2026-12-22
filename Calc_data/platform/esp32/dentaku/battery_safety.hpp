#pragma once
#include <cstdint>

namespace dentaku::battery {
enum SafetyReason : unsigned {
    CellOvervoltage = 1,
    BatteryOvercurrent = 2,
    InputOvervoltage = 4,
    GaugeHot = 8,
    TemperatureFault = 16,
    SafetyTimer = 32,
    MonitoringLost = 64,
    StopFailed = 128,
    ConfigurationIncomplete = 256
};
struct SafetyObservation {
    bool chargerValid = false, freshGauge = false, batteryPresent = false, monitoringLost = false;
    unsigned stat1 = 0, flags = 0, millivolts = 0, gaugeFlags = 0;
};
inline unsigned safetyReasons(const SafetyObservation &s) {
    unsigned r = s.monitoringLost ? MonitoringLost : 0;
    if (s.chargerValid) {
        if (s.flags & 1)
            r |= BatteryOvercurrent;
        if ((s.stat1 & 0x80) || (s.flags & 4))
            r |= InputOvervoltage;
        if ((s.stat1 & 0x18) || (s.flags & 0x80))
            r |= TemperatureFault;
        if (s.stat1 & 4)
            r |= SafetyTimer;
    }
    if (s.freshGauge && s.batteryPresent) {
        if (s.millivolts > 4220)
            r |= CellOvervoltage;
        if (s.gaugeFlags & 0x8000)
            r |= GaugeHot;
        if (s.gaugeFlags & 0x4000)
            r |= TemperatureFault;
    }
    return r;
}
class BatterySafety {
  public:
    enum class Dialog { None, Shutdown, RestartCharging };
    static constexpr unsigned criticalMask =
        CellOvervoltage | BatteryOvercurrent | InputOvervoltage | GaugeHot | StopFailed;
    void restore(unsigned reasons) {
        reasons_ = reasons;
        current_ = 0;
        shutdown_ = false;
        // A persisted noncritical reason is history, not evidence that the
        // same fault is active at boot. Keep charging interlocked and require
        // explicit approval, but allow the user to reach normal screens.
        restoredWarningPending_ = reasons != 0 && (reasons & criticalMask) == 0;
        dialog_ = (reasons & criticalMask) ? Dialog::RestartCharging : Dialog::None;
    }
    bool observe(unsigned reasons) {
        current_ = reasons;
        const auto added = reasons & ~reasons_;
        const bool restoredWarning = restoredWarningPending_ && reasons != 0 &&
                                     (reasons & reasons_) != 0 && !(reasons & criticalMask);
        restoredWarningPending_ = false;
        reasons_ |= reasons;
        if (reasons & criticalMask) {
            shutdown_ = true;
            dialog_ = Dialog::None;
        } else if (added || restoredWarning)
            dialog_ = Dialog::Shutdown;
        return added != 0;
    }
    bool locked() const {
        return reasons_ != 0;
    }
    unsigned reasons() const {
        return reasons_;
    }
    // Latest derived observation; charger status inputs may include read-to-clear
    // events, so this is not a guaranteed live temperature state.
    unsigned currentReasons() const {
        return current_;
    }
    const char *reasonText() const {
        if (reasons_ & StopFailed)
            return "Charge stop failed";
        if (reasons_ & CellOvervoltage)
            return "Battery overvoltage";
        if (reasons_ & BatteryOvercurrent)
            return "Battery overcurrent";
        if (reasons_ & InputOvervoltage)
            return "Input overvoltage";
        if (reasons_ & GaugeHot)
            return "Gauge overtemperature";
        if (reasons_ & TemperatureFault)
            return "Temperature protection";
        if (reasons_ & SafetyTimer)
            return "Charge safety timer";
        if (reasons_ & MonitoringLost)
            return "Battery monitor unavailable";
        if (reasons_ & ConfigurationIncomplete)
            return "Charge setup incomplete";
        return "Battery safety lock";
    }
    Dialog dialog() const {
        return dialog_;
    }
    bool shutdownPending() const {
        return shutdown_;
    }
    void shutdownIssued() {
        shutdown_ = false;
    }
    void requestApproval() {
        if (locked())
            dialog_ = Dialog::RestartCharging;
    }
    void cancel() {
        dialog_ = Dialog::None;
    }
    void confirmShutdown() {
        if (dialog_ == Dialog::Shutdown) {
            shutdown_ = true;
            dialog_ = Dialog::None;
        }
    }
    bool mayApprove(bool healthy) const {
        return dialog_ == Dialog::RestartCharging && healthy && current_ == 0;
    }
    bool approve(bool healthy) {
        if (!mayApprove(healthy))
            return false;
        reasons_ = 0;
        dialog_ = Dialog::None;
        shutdown_ = false;
        return true;
    }

  private:
    unsigned reasons_ = 0, current_ = 0;
    bool shutdown_ = false;
    bool restoredWarningPending_ = false;
    Dialog dialog_ = Dialog::None;
};
}
