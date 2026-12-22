#pragma once
#include <cstdint>

namespace dentaku::power {
struct Status {
    std::uint8_t charger = 0, button = 0, faults = 0;
    bool adapterPresent() const {
        return charger & 1;
    }
    bool powerKeyHeld() const {
        return button & 1;
    } // WAKE2, read-to-clear
};
struct Configuration {
    unsigned inputLimitMa = 0, chargeCurrentMa = 0, chargeVoltageMv = 0;
    bool chargingDisabled = true;
};
// TI BQ25186 Rev.A tables 6-11, 6-17, 6-19, 6-20 and 6-22.
// Bus transactions have the same read/write interface as the keypad bus.
template <class Bus> class Bq25186 {
  public:
    explicit Bq25186(Bus &bus) : bus_(bus) {}
    bool begin(bool configureCharging = false, bool configuredUsb = false) {
        ready_ = false;
        profile_ = false;
        std::uint8_t id = 0;
        if (!bus_.read(0x0c, id) || (id & 0x0f) != 1)
            return false;
        // Keep charge voltage/current, temperature protection, input-current
        // limits and the charge safety timer unchanged. Disable both watchdogs.
        if (!update(0x07, 0x03, 0x03) || !update(0x0a, 0x02, 0))
            return false;
        // Enable TS/MR events, but let firmware save before cutting SYS power.
        // Preserve wake timing. Never issue REG_RST, shutdown or reset here.
        if (!update(0x09, 0xf9, 0x01))
            return false;
        Status stale;
        if (!readStatus(stale))
            return false; // Discard the press that woke us.
        // Fault event registers are read-to-clear too. Retain their evidence
        // for the monitor instead of discarding it together with WAKE2.
        pendingFaults_ = stale.faults;
        pendingTimer_ = stale.button & 4u;
        ready_ = true;
        return !configureCharging || configureCell(configuredUsb);
    }
    bool ready() const {
        return ready_;
    }
    bool chargingProfile() const {
        return profile_;
    }
    bool chargingEnabled() const {
        return profile_ && usbActive_ && chargingAllowed_ && !chargeInterlock_;
    }
    bool setChargeInterlock(bool locked) {
        chargeInterlock_ = locked;
        if (!locked)
            return true;
        chargingAllowed_ = false;
        if (!ready_)
            return false;
        if (!update(0x04, 0x80, 0x80))
            return chargeFailure();
        return true;
    }
    bool chargingAllowed() const {
        return chargingAllowed_;
    }
    unsigned chargeSetpointMa() const {
        return configuredCurrentMa_;
    }
    // UI settings use only the already-qualified cell envelope. CHG_DIS must
    // be verified before editing ICHG; this method never enables charging.
    bool setChargeCurrent(unsigned ma) {
        if (ma < 50 || ma > 300 || ma % 50 || !ready_ || !profile_ || chargingAllowed_)
            return false;
        std::uint8_t current = 0;
        if (!bus_.read(0x04, current))
            return chargeFailure();
        if (!(current & 0x80))
            return false;
        if (!update(0x04, 0x7f, std::uint8_t(31 + (ma - 40) / 10)))
            return chargeFailure();
        configuredCurrentMa_ = ma;
        return true;
    }
    unsigned inputLimitMa() const {
        return profile_ ? (usbActive_ ? 500 : 100) : 0;
    }
    // TI Rev.A tables 6-13, 6-14, 6-18. These registers are not read-to-clear.
    bool readConfiguration(Configuration &configuration) {
        std::uint8_t voltage = 0, current = 0, input = 0;
        if (!ready_ || !bus_.read(0x03, voltage) || !bus_.read(0x04, current) ||
            !bus_.read(0x08, input))
            return false;
        constexpr unsigned inputLimits[] = {50, 100, 200, 300, 400, 500, 665, 1050};
        Configuration next;
        next.inputLimitMa = inputLimits[input & 7];
        const auto code = current & 0x7f;
        next.chargeCurrentMa = code <= 30 ? code + 5 : 40 + (code - 31) * 10;
        next.chargeVoltageMv = 3500 + 10 * (voltage & 0x7f);
        next.chargingDisabled = (current & 0x80) != 0;
        configuration = next;
        return true;
    }
    // Diagnostic-only charge-current probe. Callers must first disallow
    // charging; require both that policy state and the physical CHG_DIS bit
    // before changing REG04[6:0]. The input-current budget is untouched.
    bool setDiagnosticChargeCurrent(unsigned ma) {
        if (!ready_ || !profile_ || chargingAllowed_ || (ma != 50 && ma != 300))
            return false;
        std::uint8_t current = 0;
        if (!bus_.read(0x04, current))
            return chargeFailure();
        if ((current & 0x80) == 0)
            return false;
        const std::uint8_t code = ma == 50 ? 32 : 57;
        if (!update(0x04, 0x7f, code))
            return chargeFailure();
        return true;
    }
    // EEMB LP603449: nominal 4.19V, selected current <=300mA. Read every write back.
    // Do not enable charging until the USB host has configured the device.
    bool configureCell(bool configuredUsb = false) {
        if (!ready_)
            return false;
        profile_ = false;
        usbActive_ = false;
        if (!update(0x04, 0x80, 0x80) || !update(0x08, 0x07, configuredUsb ? 5 : 1) ||
            !update(0x03, 0x7f, 69) ||
            !update(0x04, 0xff,
                    std::uint8_t(0x80 | unsigned(31 + (configuredCurrentMa_ - 40) / 10))) ||
            !update(0x05, 0xff, 0x25) || !update(0x06, 0xf8, 0x90) || !update(0x07, 0x9f, 0x87))
            return chargeFailure();
        // ITERM=10%, precharge=2*ITERM, VINDPM=4.5V, die regulation=80C,
        // battery OCP=1.5A, UVLO=3.0V, safety timer=6h; preserve TS protection.
        profile_ = true;
        return setUsbBudget(configuredUsb);
    }
    bool setUsbBudget(bool configuredAndActive) {
        if (!ready_ || !profile_)
            return false;
        if (usbActive_ == configuredAndActive)
            return true;
        // Lower the charge demand before reducing USB's input budget.
        if (!update(0x04, 0x80, 0x80) ||
            // TMR_ILIM ILIM[2:0]: 101=500mA, 001=100mA. Preserve
            // MR_LPRESS, MR_RESET_VIN and AUTOWAKE in the upper five bits.
            !update(0x08, 0x07, configuredAndActive ? 5 : 1) ||
            (configuredAndActive && chargingAllowed_ && !chargeInterlock_ &&
             !update(0x04, 0x80, 0)))
            return chargeFailure();
        usbActive_ = configuredAndActive;
        return true;
    }
    // Charging policy is independent of the USB input-current budget. The
    // BQ25186 Rev.A CHG_DIS bit is REG04[7]; never disturb the ILIM fields.
    bool setChargingAllowed(bool allowed) {
        if (!ready_)
            return false;
        if (allowed && chargeInterlock_)
            return false;
        chargingAllowed_ = allowed;
        if (!profile_)
            return true;
        const bool shouldCharge = usbActive_ && chargingAllowed_;
        if (!update(0x04, 0x80, shouldCharge ? 0 : 0x80))
            return chargeFailure();
        return true;
    }
    bool readStatus(Status &status) {
        Status next;
        // Read the RC button flags last so an earlier failed transfer cannot
        // consume a power-key event before the caller receives it.
        if (!bus_.read(0x00, next.charger) || !bus_.read(0x02, next.faults) ||
            !bus_.read(0x01, next.button)) {
            if (profile_)
                return chargeFailure();
            ready_ = false;
            return false;
        }
        next.faults |= pendingFaults_;
        next.button |= pendingTimer_;
        pendingFaults_ = pendingTimer_ = 0;
        status = next;
        return true;
    }
    bool requestShip() {
        if (!ready_)
            return false;
        if (profile_ && !setUsbBudget(false))
            return false;
        std::uint8_t value = 0;
        if (!bus_.read(0x09, value) || !(value & 1))
            return false;
        // EN_RST_SHIP=10 (ship), never 01 (shutdown) or 11 (reset).
        // REG_RST=0; retain EN_PUSH and the pushbutton timing/action bits.
        return bus_.write(0x09, std::uint8_t((value & 0x1f) | 0x40));
    }
    bool requestShutdown() {
        // TI Rev.A Table 6-19: 01=Shutdown, 10=Ship, 11=reset.
        // With VIN present the cutoff is pending until VIN is removed.
        // Do not lower ILIM or reset protection registers here.
        if (!ready_)
            return false;
        chargingAllowed_ = false;
        if (!update(0x04, 0x80, 0x80))
            return false;
        std::uint8_t value = 0;
        if (!bus_.read(0x09, value))
            return false;
        return bus_.write(0x09, std::uint8_t((value & 0x1f) | 0x20));
    }
    bool cancelShipRequest() {
        if (!ready_)
            return false;
        std::uint8_t value = 0;
        // EN_PUSH is the required button path that can wake the live MCU.
        // Refuse to touch the register if that recovery path is disabled.
        if (!bus_.read(0x09, value) || !(value & 0x01))
            return false;
        // EN_RST_SHIP[1:0]=00 cancels a pending action; REG_RST must be 0.
        // Preserve EN_PUSH, button actions and timing; verify the write.
        return update(0x09, 0xe0, 0x00);
    }

  private:
    bool chargeFailure() {
        // Best effort only: a failed physical bus cannot guarantee a stop.
        std::uint8_t value = 0;
        if (bus_.read(0x04, value))
            bus_.write(0x04, std::uint8_t(value | 0x80));
        ready_ = false;
        profile_ = false;
        usbActive_ = false;
        return false;
    }
    bool update(std::uint8_t reg, std::uint8_t mask, std::uint8_t value) {
        std::uint8_t current = 0, verify = 0;
        if (!bus_.read(reg, current))
            return false;
        const auto desired = std::uint8_t((current & ~mask) | (value & mask));
        return bus_.write(reg, desired) && bus_.read(reg, verify) && verify == desired;
    }
    Bus &bus_;
    bool ready_ = false, profile_ = false, usbActive_ = false, chargingAllowed_ = true,
         chargeInterlock_ = false;
    unsigned configuredCurrentMa_ = 300;
    std::uint8_t pendingFaults_ = 0, pendingTimer_ = 0;
};

// Defer the BQ's ship request until VIN is gone. Setting EN_RST_SHIP while
// USB is still supplying VIN suppresses normal wake events before SYS drops.
class ShipSequence {
  public:
    template <class Driver> bool begin(Driver &driver, bool adapterPresent) {
        waiting_ = true;
        issued_ = false;
        return service(driver, adapterPresent);
    }
    template <class Driver> bool service(Driver &driver, bool adapterPresent) {
        if (!waiting_ || issued_ || adapterPresent)
            return true;
        if (!driver.requestShip())
            return false;
        issued_ = true;
        return true;
    }
    template <class Driver> bool resume(Driver &driver) {
        if (!waiting_)
            return true;
        if (!driver.cancelShipRequest())
            return false;
        waiting_ = false;
        issued_ = false;
        return true;
    }
    bool issued() const {
        return issued_;
    }
    bool waiting() const {
        return waiting_;
    }

  private:
    bool waiting_ = false, issued_ = false;
};

// Preserve the read-to-clear WAKE2 event until charger recovery and Ship
// cancellation both succeed. A true return from tryResume() is a one-shot
// request for the caller to restart the MCU.
class WakeRequest {
  public:
    void observe(const Status &status) {
        pending_ |= status.powerKeyHeld();
    }
    bool pending() const {
        return pending_;
    }
    void clear() {
        pending_ = false;
        reinitialize_ = false;
    }
    template <class Driver>
    bool tryResume(Driver &driver, ShipSequence &sequence, bool configuredUsb) {
        if (!pending_)
            return false;
        if (reinitialize_ || !driver.ready() || !driver.chargingProfile()) {
            if (!driver.begin(true, configuredUsb))
                return false;
            reinitialize_ = false;
        }
        if (!driver.setUsbBudget(configuredUsb))
            return false;
        if (!sequence.resume(driver)) {
            // A failed cancel may have been an EN_PUSH refusal or a write whose
            // readback failed after taking effect. Reinitialize the configured
            // profile on the next attempt, which also restores EN_PUSH safely.
            reinitialize_ = true;
            return false;
        }
        clear();
        return true;
    }

  private:
    bool pending_ = false, reinitialize_ = false;
};
} // namespace dentaku::power
