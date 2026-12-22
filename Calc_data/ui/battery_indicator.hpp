#pragma once

#include <string>

namespace dentaku::ui {
enum class BatteryFlow { Unknown, Idle, Discharging, Charging, Full, Fault, ChargeDone };

// UI-only snapshot. Producers may refresh this independently of the shell.
struct BatteryIndicator {
    bool enabled = false;
    bool available = false;
    bool present = false;
    bool percentageValid = false;
    bool chargeLocked = false;
    unsigned percent = 0;
    unsigned millivolts = 0;
    BatteryFlow flow = BatteryFlow::Unknown;

    bool operator==(const BatteryIndicator &other) const {
        return enabled == other.enabled && available == other.available &&
               present == other.present && percentageValid == other.percentageValid &&
               percent == other.percent && millivolts == other.millivolts && flow == other.flow &&
               chargeLocked == other.chargeLocked;
    }
    bool operator!=(const BatteryIndicator &other) const {
        return !(*this == other);
    }

    bool samePresentation(const BatteryIndicator &other) const {
        return enabled == other.enabled && flow == other.flow &&
               chargeLocked == other.chargeLocked && percentageValid == other.percentageValid &&
               (!percentageValid || percent == other.percent) && text() == other.text();
    }

    std::string text() const {
        if (!enabled || !available || !present)
            return "--";
        // Charger termination and the gauge's learned full-capacity estimate
        // are independent. Do not fabricate a 100% SOC when only the former
        // is confirmed. The raw estimate remains available in diagnostics.
        if (flow == BatteryFlow::ChargeDone)
            return "DONE";
        if (percentageValid && percent <= 100)
            return "~" + std::to_string(percent) + "%";
        if (millivolts >= 2500 && millivolts <= 4500) {
            const auto hundredths = (millivolts + 5) / 10;
            const auto fraction = std::to_string(hundredths % 100);
            return std::to_string(hundredths / 100) + "." + (fraction.size() == 1 ? "0" : "") +
                   fraction + "V";
        }
        return "--";
    }
};
}
