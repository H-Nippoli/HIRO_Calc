#pragma once

#include <cstdint>

namespace dentaku::battery {

// Read-only access to the BQ27427 standard command register window.
// All word values are little-endian as specified by TI's TRM.
template <class Bus> class Bq27427 {
  public:
    static constexpr std::uint8_t address = 0x55;

    struct Snapshot {
        std::uint16_t temperatureDeciKelvin = 0; // Temperature(), 0.1 K
        std::uint16_t voltageMillivolts = 0;
        std::uint16_t flags = 0;
        std::uint16_t remainingCapacityMah = 0;
        std::uint16_t fullChargeCapacityMah = 0;
        std::int16_t averageCurrentMilliamps = 0;
        std::int16_t averagePowerMilliwatts = 0;
        std::uint16_t stateOfChargePercent = 0;
        bool present = false;
        bool rawSocValid = false;
        bool socReady = false;
        bool plausibleVoltage = false;
    };

    explicit Bq27427(Bus &bus) : bus_(bus) {}

    // Reads a coherent-in-call set of standard commands. On any bus failure,
    // destination is left untouched. It never sends a command or writes data.
    bool read(Snapshot &destination) {
        std::uint8_t core[16]{};
        std::uint8_t tail[6]{};
        if (!bus_.readBlock(0x02, core, sizeof(core)) || !bus_.readBlock(0x18, tail, sizeof(tail)))
            return false;

        Snapshot next{};
        next.temperatureDeciKelvin = word(core + 0);
        next.voltageMillivolts = word(core + 2);
        next.flags = word(core + 4);
        next.remainingCapacityMah = word(core + 10);
        next.fullChargeCapacityMah = word(core + 12);
        next.averageCurrentMilliamps = static_cast<std::int16_t>(word(core + 14));
        next.averagePowerMilliwatts = static_cast<std::int16_t>(word(tail));
        next.stateOfChargePercent = word(tail + 4);
        next.present = (next.flags & flagBatteryDetected) != 0;
        next.rawSocValid = next.stateOfChargePercent <= 100;
        next.socReady =
            next.rawSocValid && next.present && (next.flags & (flagItpor | flagConfigUpdate)) == 0;
        // The part measures a single-cell Li-based pack. This plausibility
        // gate prevents zero/disconnected or out-of-range readings being used
        // as a battery percentage proxy; it does not assert SOC calibration.
        next.plausibleVoltage = next.voltageMillivolts >= 2500 && next.voltageMillivolts <= 5000;
        destination = next;
        return true;
    }

    static constexpr std::uint16_t flagItpor = 0x0020;
    static constexpr std::uint16_t flagConfigUpdate = 0x0010;
    static constexpr std::uint16_t flagBatteryDetected = 0x0008;

  private:
    Bus &bus_;
    static std::uint16_t word(const std::uint8_t *bytes) {
        return static_cast<std::uint16_t>(bytes[0]) |
               static_cast<std::uint16_t>(static_cast<std::uint16_t>(bytes[1]) << 8);
    }
};

} // namespace dentaku::battery
