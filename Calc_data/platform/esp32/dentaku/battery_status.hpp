#pragma once

#include "bq25186.hpp"
#include "bq27427.hpp"
#include "ui/battery_indicator.hpp"

namespace dentaku::battery {

// Convert one successful gauge read and the current charger observations into
// the UI's deliberately small, display-only battery model.
template <class Snapshot>
ui::BatteryIndicator makeBatteryIndicator(const Snapshot &gauge, bool available,
                                          const power::Status &charger, bool chargerReady,
                                          bool chargingEnabled) {
    ui::BatteryIndicator result{};
    result.enabled = true;
    result.available = available;
    result.present = available && gauge.present && gauge.plausibleVoltage;
    result.millivolts = available ? gauge.voltageMillivolts : 0;
    result.percentageValid = available && result.present && gauge.socReady && gauge.rawSocValid &&
                             gauge.plausibleVoltage;
    result.percent = result.percentageValid ? gauge.stateOfChargePercent : 0;

    if (!available || !result.present) {
        result.flow = ui::BatteryFlow::Unknown;
        return result;
    }

    const bool chargerFault = chargerReady && (charger.button & 0xd8u) != 0;
    constexpr std::uint16_t gaugeTemperatureFaults = 0xc000u; // OT | UT
    if (chargerFault || (gauge.flags & gaugeTemperatureFaults) != 0) {
        result.flow = ui::BatteryFlow::Fault;
        return result;
    }

    const bool adapter = charger.adapterPresent();
    const unsigned chargeState = (charger.charger >> 5) & 0x03u; // STATUS0[6:5]
    constexpr std::uint16_t gaugeFull = 0x0200u;                 // Flags() high-byte FC
    if (!chargerReady) {
        result.flow = ui::BatteryFlow::Unknown;
    } else if (gauge.averageCurrentMilliamps < -5) {
        // VIN can coexist with battery supplementation. Do not report net
        // charging or full while the gauge actually reports discharge.
        result.flow = ui::BatteryFlow::Discharging;
    } else if (adapter && chargingEnabled && chargeState == 3u && result.percentageValid &&
               (gauge.flags & gaugeFull) != 0) {
        result.flow = ui::BatteryFlow::Full;
    } else if (adapter && chargingEnabled && chargeState == 3u) {
        // STATUS0=3 also covers host-disabled charging; require the verified
        // charging policy above before reporting normal IC termination.
        result.flow = ui::BatteryFlow::ChargeDone;
    } else if (adapter && chargerReady && chargingEnabled &&
               (chargeState == 1u || chargeState == 2u)) {
        result.flow =
            gauge.averageCurrentMilliamps > 5 ? ui::BatteryFlow::Charging : ui::BatteryFlow::Idle;
    } else if (!adapter) {
        result.flow = ui::BatteryFlow::Discharging;
    } else {
        result.flow = ui::BatteryFlow::Idle;
    }
    return result;
}

} // namespace dentaku::battery
