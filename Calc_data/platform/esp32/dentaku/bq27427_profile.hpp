#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

namespace dentaku::battery {

// Explicit, one-shot profile configuration for the EEMB 1100 mAh cell.
// inspect() never changes profile data, but temporarily unseals a SEALED gauge
// to read its State subclass and restores the original access state. The only
// profile-data mutator is configureEemb1100().
template <class Bus, class Clock> class Bq27427Profile {
  public:
    static constexpr std::uint8_t address = 0x55;
    static constexpr std::uint16_t expectedDeviceType = 0x0427;
    static constexpr std::uint16_t supportedFirmwareVersion = 0x0202;
    static constexpr std::uint16_t chemistry1202 = 0x1202;
    static constexpr std::uint16_t targetCapacityMah = 1100;
    static constexpr std::uint16_t targetEnergyMwh = 4070;
    static constexpr std::uint16_t targetTerminateMv = 3000;
    // Design margin above the nominal 30 mA charger termination threshold.
    // This is a project choice based on TI's related-gauge guard-band guidance;
    // full-charge detection has not yet been confirmed by a device test.
    static constexpr std::uint16_t targetTaperRate = 275;

    struct Inspection {
        std::uint16_t controlStatus = 0;
        std::uint16_t deviceType = 0;
        std::uint16_t firmwareVersion = 0;
        std::uint16_t chemistryId = 0;
        std::uint16_t flags = 0;
        std::array<std::uint8_t, 32> stateBlock{};
        std::uint8_t stateChecksum = 0;
        bool blockChecksumValid = false;
        std::array<std::uint8_t, 32> calibrationBlock{};
        std::uint8_t calibrationChecksum = 0;
        bool calibrationChecksumValid = false;
        std::uint8_t ccGainSignByte = 0;
        bool calibrationPolarityCorrect = false;
        std::uint16_t designCapacityMah = 0;
        std::uint16_t designEnergyMwh = 0;
        std::uint16_t terminateVoltageMv = 0;
        std::uint16_t taperRate = 0;
        bool sealed = false;
    };

    struct ChemistryInspection {
        std::array<std::uint8_t, 32> block{};
        std::uint8_t checksum = 0;
        bool checksumValid = false;
        bool sealed = false;
        bool accessRestored = true;
        std::uint16_t chargeTerminationVoltageMv = 0;
        std::uint16_t taperVoltageMv = 0;
    };

    struct Result {
        bool success = false;
        bool cleanupSucceeded = true;
        bool configUpdateExited = true;
        bool resealed = true;
        bool afterInspectionValid = false;
        std::uint8_t expectedBlockChecksum = 0;
        std::uint8_t actualBlockChecksum = 0;
        bool blockReadbackValid = false;
        unsigned blockReadbackAttempts = 0;
        bool polarityCorrectionPerformed = false;
        std::uint8_t expectedCalibrationChecksum = 0;
        std::uint8_t actualCalibrationChecksum = 0;
        bool calibrationReadbackValid = false;
        unsigned calibrationReadbackAttempts = 0;
        std::string status;
        Inspection before{};
        Inspection after{};
    };

    Bq27427Profile(Bus &bus, Clock &clock) : bus_(bus), clock_(clock) {}

    bool inspect(Inspection &out, std::string &status) {
        lastInspectCleanupSucceeded_ = true;
        Inspection next{};
        if (!controlRead(0x0000, next.controlStatus))
            return fail(status, "CONTROL_STATUS read failed");
        next.sealed = (next.controlStatus & 0x2000u) != 0;
        if (!controlRead(0x0001, next.deviceType))
            return fail(status, "DEVICE_TYPE read failed");
        if (next.deviceType != expectedDeviceType) {
            out = next;
            return fail(status, "Unexpected DEVICE_TYPE");
        }
        if (!controlRead(0x0002, next.firmwareVersion))
            return fail(status, "FW_VERSION read failed");
        if (!controlRead(0x0008, next.chemistryId))
            return fail(status, "CHEM_ID read failed");
        if (!readFlags(next.flags))
            return fail(status, "Flags read failed");
        // DataClass/DataBlock/BlockDataControl are inaccessible while SEALED.
        // Temporarily unseal only to inspect this block, then restore the
        // original access state on every success and failure path.
        bool temporaryUnseal = false;
        if (next.sealed) {
            std::uint16_t statusWord = 0;
            if (!unseal() || !controlRead(0x0000, statusWord) || (statusWord & 0x2000u)) {
                lastInspectCleanupSucceeded_ = cleanupSeal();
                return fail(status, "Temporary UNSEAL for inspection failed");
            }
            temporaryUnseal = true;
        }
        const bool blockRead =
            selectDataBlock(stateBlockClass) && readByte(0x60, next.stateChecksum) &&
            readBlock(0x40, next.stateBlock.data(), next.stateBlock.size()) &&
            selectDataBlock(calibrationBlockClass) && readByte(0x60, next.calibrationChecksum) &&
            readBlock(0x40, next.calibrationBlock.data(), next.calibrationBlock.size());
        const bool stateResealed = !temporaryUnseal || cleanupSeal();
        lastInspectCleanupSucceeded_ = stateResealed;
        if (!blockRead)
            return fail(status, "State block read failed");
        if (!stateResealed)
            return fail(status, "Inspection read succeeded but resealing failed");
        next.blockChecksumValid = blockChecksum(next.stateBlock) == next.stateChecksum;
        next.designCapacityMah = beWord(&next.stateBlock[6]);
        next.designEnergyMwh = beWord(&next.stateBlock[8]);
        next.terminateVoltageMv = beWord(&next.stateBlock[10]);
        next.taperRate = beWord(&next.stateBlock[21]);
        next.calibrationChecksumValid =
            blockChecksum(next.calibrationBlock) == next.calibrationChecksum;
        next.ccGainSignByte = next.calibrationBlock[ccGainSignOffset];
        next.calibrationPolarityCorrect =
            next.calibrationChecksumValid && (next.ccGainSignByte & ccGainSignMask) == 0;
        out = next;
        if (!next.blockChecksumValid)
            return fail(status, "State block checksum mismatch");
        if (!next.calibrationChecksumValid)
            return fail(status, "Calibration block checksum mismatch");
        status = "OK";
        return true;
    }

    // Diagnostic-only read of Chemistry Info class 109, block 0. This never
    // writes chemistry data; a sealed gauge is temporarily unsealed and
    // resealed using the same cleanup path as inspect().
    bool inspectChemistry(ChemistryInspection &out, std::string &status) {
        ChemistryInspection next{};
        std::uint16_t controlStatus = 0;
        if (!controlRead(0x0000, controlStatus))
            return fail(status, "CONTROL_STATUS read failed");
        next.sealed = (controlStatus & 0x2000u) != 0;
        std::uint16_t device = 0;
        if (!controlRead(0x0001, device))
            return fail(status, "DEVICE_TYPE read failed");
        if (device != expectedDeviceType) {
            out = next;
            return fail(status, "Unexpected DEVICE_TYPE");
        }
        std::uint16_t firmware = 0;
        if (!controlRead(0x0002, firmware))
            return fail(status, "FW_VERSION read failed");
        if (firmware != supportedFirmwareVersion) {
            out = next;
            return fail(status, "Unsupported FW_VERSION; Chemistry Info read not attempted");
        }
        bool temporaryUnseal = false;
        if (next.sealed) {
            std::uint16_t statusWord = 0;
            if (!unseal() || !controlRead(0x0000, statusWord) || (statusWord & 0x2000u)) {
                next.accessRestored = cleanupSeal();
                out = next;
                return fail(status, "Temporary UNSEAL for chemistry inspection failed");
            }
            temporaryUnseal = true;
        }
        const bool blockRead = selectDataBlock(chemistryInfoBlockClass) &&
                               readByte(0x60, next.checksum) &&
                               readBlock(0x40, next.block.data(), next.block.size());
        const bool accessRestored = !temporaryUnseal || cleanupSeal();
        next.accessRestored = accessRestored;
        if (blockRead) {
            next.checksumValid = blockChecksum(next.block) == next.checksum;
            next.chargeTerminationVoltageMv = beWord(&next.block[6]);
            next.taperVoltageMv = beWord(&next.block[8]);
        }
        out = next;
        if (!blockRead)
            return fail(status, "Chemistry Info block read failed");
        if (!accessRestored)
            return fail(status, "Chemistry Info read succeeded but resealing failed");
        if (!next.checksumValid)
            return fail(status, "Chemistry Info block checksum mismatch");
        status = "OK";
        return true;
    }

    Result configureEemb1100() {
        Result result{};
        std::string why;
        if (!inspect(result.before, why)) {
            result.status = why;
            result.cleanupSucceeded = lastInspectCleanupSucceeded_;
            return result;
        }
        if (result.before.deviceType != expectedDeviceType) {
            result.status = "Unexpected DEVICE_TYPE; no writes performed";
            return result;
        }
        if (result.before.firmwareVersion != supportedFirmwareVersion) {
            result.status = "Unsupported FW_VERSION; configuration commands were not sent";
            return result;
        }

        const bool needChem = result.before.chemistryId != chemistry1202;
        const bool needData =
            needChem || !hasTargetProfile(result.before) || (result.before.flags & 0x0020u) != 0;
        const bool needPolarity = needChem || !result.before.calibrationPolarityCorrect;
        if (!needChem && !needData && !needPolarity) {
            result.after = result.before;
            if (!result.before.sealed) {
                result.resealed = cleanupSeal();
                if (!result.resealed) {
                    result.cleanupSucceeded = false;
                    result.status = "Already configured, but sealing failed";
                    return result;
                }
                result.after.sealed = true;
                result.after.controlStatus |= 0x2000u;
            }
            result.afterInspectionValid = true;
            result.status = "Already configured; no writes performed";
            result.success = true;
            return result;
        }

        const bool wasSealed = result.before.sealed;
        bool unsealAttempted = false;
        bool cfgMayBeActive = false;
        bool configurationStarted = false;
        bool operationOk = true;
        if (wasSealed) {
            unsealAttempted = true;
            if (!unseal()) {
                operationOk = false;
                why = "UNSEAL failed";
            } else {
                std::uint16_t statusWord = 0;
                if (!controlRead(0x0000, statusWord) || (statusWord & 0x2000u)) {
                    operationOk = false;
                    why = "Gauge remained sealed after UNSEAL";
                }
            }
        }

        if (operationOk && needChem) {
            cfgMayBeActive = true;
            configurationStarted = true;
            if (!enterConfigUpdate()) {
                operationOk = false;
                why = "Entering CONFIG UPDATE for chemistry failed";
            } else if (!writeControl(0x0031)) {
                operationOk = false;
                why = "CHEM_B command failed";
            } else if (!exitConfigUpdate()) {
                operationOk = false;
                why = "SOFT_RESET after chemistry failed";
            } else {
                cfgMayBeActive = false;
                clock_.delayMs(2000);
                std::uint16_t chem = 0;
                std::uint16_t accessStatus = 0;
                if (!ensureUnsealedForNextUpdate(accessStatus) || !controlRead(0x0008, chem) ||
                    chem != chemistry1202) {
                    operationOk = false;
                    why = "CHEM_B verification or post-reset access recovery failed";
                }
            }
        }

        if (operationOk && (needData || needPolarity)) {
            cfgMayBeActive = true;
            configurationStarted = true;
            if (!enterConfigUpdate()) {
                operationOk = false;
                why = "Entering CONFIG UPDATE for State data failed";
            } else {
                bool updated = true;
                if (needData)
                    updated = updateStateBlock();
                const bool calibrationAttempted = updated && needPolarity;
                if (needData) {
                    result.expectedBlockChecksum = lastExpectedBlockChecksum_;
                    result.actualBlockChecksum = lastActualBlockChecksum_;
                    result.blockReadbackValid = lastBlockReadbackValid_;
                    result.blockReadbackAttempts = lastBlockReadbackAttempts_;
                }
                if (calibrationAttempted) {
                    updated = updateCalibrationPolarity();
                    result.polarityCorrectionPerformed = lastCalibrationCorrectionPerformed_;
                    result.expectedCalibrationChecksum = lastExpectedCalibrationChecksum_;
                    result.actualCalibrationChecksum = lastActualCalibrationChecksum_;
                    result.calibrationReadbackValid = lastCalibrationReadbackValid_;
                    result.calibrationReadbackAttempts = lastCalibrationReadbackAttempts_;
                }
                if (!updated) {
                    operationOk = false;
                    why = calibrationAttempted
                              ? "Calibration polarity update/checksum verification failed"
                              : "State data update/checksum verification failed";
                } else if (!exitConfigUpdate()) {
                    operationOk = false;
                    why = "SOFT_RESET after State data update failed";
                } else {
                    cfgMayBeActive = false;
                    clock_.delayMs(2000);
                }
            }
        }

        if (!operationOk) {
            if (cfgMayBeActive) {
                result.configUpdateExited = cleanupExitConfigUpdate();
                result.cleanupSucceeded = result.configUpdateExited;
            }
            if (wasSealed || unsealAttempted || configurationStarted) {
                result.resealed = cleanupSeal();
                result.cleanupSucceeded = result.cleanupSucceeded && result.resealed;
            }
            std::string ignoredStatus;
            result.afterInspectionValid = inspect(result.after, ignoredStatus);
            result.cleanupSucceeded = result.cleanupSucceeded && lastInspectCleanupSucceeded_;
            result.status = why;
            return result;
        }

        // A successful explicit configuration always leaves the gauge SEALED,
        // even if it was UNSEALED when this API was called.
        result.resealed = cleanupSeal();
        if (!result.resealed) {
            result.cleanupSucceeded = false;
            result.status = "Configuration completed, but resealing failed";
            return result;
        }

        // SOFT_RESET can auto-seal and impose a four-second unseal lockout.
        // Wait beyond that window before final inspect, which may need a
        // temporary UNSEAL to examine the State block.
        clock_.delayMs(4000);
        if (!inspect(result.after, why) || result.after.deviceType != expectedDeviceType ||
            result.after.chemistryId != chemistry1202 || !hasTargetProfile(result.after) ||
            !result.after.calibrationPolarityCorrect) {
            result.cleanupSucceeded = lastInspectCleanupSucceeded_;
            result.status = why == "OK" ? "Final profile verification failed" : why;
            return result;
        }
        result.after.sealed = true;
        result.after.controlStatus |= 0x2000u;
        result.afterInspectionValid = true;
        result.success = true;
        result.status = "Configured and verified";
        return result;
    }

  private:
    static constexpr std::uint16_t flagConfigUpdate = 0x0010;
    static constexpr std::uint16_t stateBlockClass = 0x52;
    static constexpr std::uint16_t calibrationBlockClass = 0x69;
    static constexpr std::uint16_t chemistryInfoBlockClass = 0x6d;
    // TI support identified this BQ27427 ROM polarity quirk; Zephyr's driver
    // applies the corresponding idempotent bit-7 clear in subclass 105.
    static constexpr std::size_t ccGainSignOffset = 5;
    static constexpr std::uint8_t ccGainSignMask = 0x80;

    Bus &bus_;
    Clock &clock_;
    bool lastInspectCleanupSucceeded_ = true;
    std::uint8_t lastExpectedBlockChecksum_ = 0;
    std::uint8_t lastActualBlockChecksum_ = 0;
    bool lastBlockReadbackValid_ = false;
    unsigned lastBlockReadbackAttempts_ = 0;
    bool lastCalibrationCorrectionPerformed_ = false;
    std::uint8_t lastExpectedCalibrationChecksum_ = 0;
    std::uint8_t lastActualCalibrationChecksum_ = 0;
    bool lastCalibrationReadbackValid_ = false;
    unsigned lastCalibrationReadbackAttempts_ = 0;

    static bool fail(std::string &status, const char *message) {
        status = message;
        return false;
    }
    static std::uint16_t leWord(const std::uint8_t *p) {
        return static_cast<std::uint16_t>(p[0]) |
               static_cast<std::uint16_t>(static_cast<std::uint16_t>(p[1]) << 8);
    }
    static std::uint16_t beWord(const std::uint8_t *p) {
        return static_cast<std::uint16_t>(static_cast<std::uint16_t>(p[0]) << 8) |
               static_cast<std::uint16_t>(p[1]);
    }
    static void putBeWord(std::uint8_t *p, std::uint16_t value) {
        p[0] = static_cast<std::uint8_t>(value >> 8);
        p[1] = static_cast<std::uint8_t>(value);
    }
    static std::uint8_t blockChecksum(const std::array<std::uint8_t, 32> &block) {
        unsigned sum = 0;
        for (const auto byte : block)
            sum += byte;
        return static_cast<std::uint8_t>(0xffu - (sum & 0xffu));
    }
    static bool hasTargetProfile(const Inspection &info) {
        return info.blockChecksumValid && info.designCapacityMah == targetCapacityMah &&
               info.designEnergyMwh == targetEnergyMwh &&
               info.terminateVoltageMv == targetTerminateMv && info.taperRate == targetTaperRate;
    }

    bool packetDone(bool ok) {
        clock_.delayMs(1); // TI tBUF >= 66 us, also after failed transactions.
        return ok;
    }
    bool writeByte(std::uint8_t reg, std::uint8_t value) {
        return packetDone(bus_.write(reg, value));
    }
    bool readByte(std::uint8_t reg, std::uint8_t &value) {
        return packetDone(bus_.read(reg, value));
    }
    bool readBlock(std::uint8_t reg, std::uint8_t *data, std::size_t count) {
        return packetDone(bus_.readBlock(reg, data, count));
    }
    bool writeControl(std::uint16_t command) {
        // At >100 kHz TI requires separate one-byte writes with tBUF between.
        clock_.delayMs(500); // Keep standard Control commands at <= 2 per second.
        if (!writeByte(0x00, static_cast<std::uint8_t>(command)) ||
            !writeByte(0x01, static_cast<std::uint8_t>(command >> 8)))
            return false;
        return true;
    }
    bool controlRead(std::uint16_t command, std::uint16_t &value) {
        if (!writeControl(command))
            return false;
        // TRM limits standard commands to at most twice per second.
        std::uint8_t bytes[2]{};
        if (!readBlock(0x00, bytes, 2))
            return false;
        value = leWord(bytes);
        return true;
    }
    bool readFlags(std::uint16_t &flags) {
        std::uint8_t bytes[2]{};
        clock_.delayMs(500);
        if (!readBlock(0x06, bytes, 2))
            return false;
        flags = leWord(bytes);
        return true;
    }
    bool waitConfigFlag(bool set, unsigned timeoutMs) {
        const unsigned interval = 500;
        unsigned elapsed = 0;
        while (true) {
            std::uint16_t flags = 0;
            if (!readFlags(flags))
                return false;
            if (((flags & flagConfigUpdate) != 0) == set)
                return true;
            elapsed += interval;
            if (elapsed >= timeoutMs)
                return false;
        }
    }
    bool enterConfigUpdate() {
        if (!writeControl(0x0013))
            return false;
        clock_.delayMs(1100); // TRM §8.5 minimum, then confirm CFGUPMODE.
        return waitConfigFlag(true, 1000);
    }
    bool exitConfigUpdate() {
        if (!writeControl(0x0042))
            return false;
        return waitConfigFlag(false, 1000);
    }
    bool cleanupExitConfigUpdate() {
        const bool sent = writeControl(0x0042);
        const bool exited = waitConfigFlag(false, 1000);
        return sent && exited;
    }
    bool unseal() {
        // TI's default example uses Control(0x8000) twice consecutively.
        return writeControl(0x8000) && writeControl(0x8000);
    }
    bool cleanupSeal() {
        std::uint16_t flags = 0;
        if (readFlags(flags) && (flags & flagConfigUpdate) != 0) {
            const bool sentReset = writeControl(0x0042);
            const bool exited = waitConfigFlag(false, 1000);
            if (!sentReset || !exited)
                return false;
        }
        std::uint16_t status = 0;
        if (!controlRead(0x0000, status))
            return false;
        if ((status & 0x2000u) != 0)
            return true;
        if (!writeControl(0x0020))
            return false;
        return controlRead(0x0000, status) && (status & 0x2000u) != 0;
    }
    bool ensureUnsealedForNextUpdate(std::uint16_t &status) {
        if (!controlRead(0x0000, status))
            return false;
        if ((status & 0x2000u) == 0)
            return true;
        // Update Status bit 7 may auto-seal at SOFT_RESET. TI locks out
        // unsealing for 4 seconds after that event; STATUS queries do not
        // restart the timer, but another protected subcommand would.
        clock_.delayMs(4000);
        if (!unseal() || !controlRead(0x0000, status))
            return false;
        return (status & 0x2000u) == 0;
    }
    bool selectDataBlock(std::uint16_t dataClass) {
        if (!writeByte(0x61, 0x00) || !writeByte(0x3e, static_cast<std::uint8_t>(dataClass)) ||
            !writeByte(0x3f, 0x00))
            return false;
        clock_.delayMs(5); // TRM §8.5: allow the selected block window to settle.
        return true;
    }
    bool selectStateBlock() {
        return selectDataBlock(stateBlockClass);
    }
    bool updateStateBlock() {
        lastExpectedBlockChecksum_ = 0;
        lastActualBlockChecksum_ = 0;
        lastBlockReadbackValid_ = false;
        lastBlockReadbackAttempts_ = 0;
        if (!selectStateBlock())
            return false;
        std::uint8_t oldChecksum = 0;
        std::array<std::uint8_t, 32> oldBlock{};
        if (!readByte(0x60, oldChecksum) || !readBlock(0x40, oldBlock.data(), oldBlock.size()) ||
            blockChecksum(oldBlock) != oldChecksum)
            return false;

        auto newBlock = oldBlock;
        putBeWord(&newBlock[6], targetCapacityMah);
        putBeWord(&newBlock[8], targetEnergyMwh);
        putBeWord(&newBlock[10], targetTerminateMv);
        putBeWord(&newBlock[21], targetTaperRate);

        for (std::size_t i = 0; i < newBlock.size(); ++i) {
            if (newBlock[i] != oldBlock[i] &&
                !writeByte(static_cast<std::uint8_t>(0x40 + i), newBlock[i]))
                return false;
        }
        lastExpectedBlockChecksum_ = blockChecksum(newBlock);
        if (!writeByte(0x60, lastExpectedBlockChecksum_))
            return false;

        // TI TRM SLUUCD5 §8.5's subclass 89 example waits 5 ms after the
        // checksum write, reselects the block, then waits another 5 ms before
        // reading the computed checksum. At most 11 readbacks bound retries;
        // transaction time and block-selection delays also consume time.
        clock_.delayMs(5);
        for (unsigned elapsed = 0; elapsed <= 100; elapsed += 10) {
            if (!selectStateBlock())
                return false;
            std::uint8_t verifyChecksum = 0;
            std::array<std::uint8_t, 32> verifyBlock{};
            ++lastBlockReadbackAttempts_;
            if (readByte(0x60, verifyChecksum) &&
                readBlock(0x40, verifyBlock.data(), verifyBlock.size())) {
                lastActualBlockChecksum_ = verifyChecksum;
                lastBlockReadbackValid_ = verifyBlock == newBlock &&
                                          verifyChecksum == blockChecksum(verifyBlock) &&
                                          verifyChecksum == lastExpectedBlockChecksum_;
                if (lastBlockReadbackValid_)
                    return true;
            }
            if (elapsed < 100)
                clock_.delayMs(10);
        }
        return false;
    }
    bool updateCalibrationPolarity() {
        lastCalibrationCorrectionPerformed_ = false;
        lastExpectedCalibrationChecksum_ = 0;
        lastActualCalibrationChecksum_ = 0;
        lastCalibrationReadbackValid_ = false;
        lastCalibrationReadbackAttempts_ = 0;
        if (!selectDataBlock(calibrationBlockClass))
            return false;
        std::uint8_t oldChecksum = 0;
        std::array<std::uint8_t, 32> oldBlock{};
        if (!readByte(0x60, oldChecksum) || !readBlock(0x40, oldBlock.data(), oldBlock.size()) ||
            blockChecksum(oldBlock) != oldChecksum)
            return false;
        if ((oldBlock[ccGainSignOffset] & ccGainSignMask) == 0) {
            lastExpectedCalibrationChecksum_ = oldChecksum;
            lastActualCalibrationChecksum_ = oldChecksum;
            lastCalibrationReadbackValid_ = true;
            lastCalibrationReadbackAttempts_ = 1;
            return true;
        }

        auto newBlock = oldBlock;
        newBlock[ccGainSignOffset] = static_cast<std::uint8_t>(
            newBlock[ccGainSignOffset] & static_cast<std::uint8_t>(~ccGainSignMask));
        // Only bit 7 of CC Gain is project-authorized. Preserve its other bits
        // and all other 31 calibration bytes, including the factory gain.
        if (!writeByte(static_cast<std::uint8_t>(0x40 + ccGainSignOffset),
                       newBlock[ccGainSignOffset]))
            return false;
        lastExpectedCalibrationChecksum_ = blockChecksum(newBlock);
        if (!writeByte(0x60, lastExpectedCalibrationChecksum_))
            return false;
        lastCalibrationCorrectionPerformed_ = true;

        clock_.delayMs(5);
        for (unsigned elapsed = 0; elapsed <= 100; elapsed += 10) {
            if (!selectDataBlock(calibrationBlockClass))
                return false;
            std::uint8_t verifyChecksum = 0;
            std::array<std::uint8_t, 32> verifyBlock{};
            ++lastCalibrationReadbackAttempts_;
            if (readByte(0x60, verifyChecksum) &&
                readBlock(0x40, verifyBlock.data(), verifyBlock.size())) {
                lastActualCalibrationChecksum_ = verifyChecksum;
                lastCalibrationReadbackValid_ = verifyBlock == newBlock &&
                                                verifyChecksum == blockChecksum(verifyBlock) &&
                                                verifyChecksum == lastExpectedCalibrationChecksum_;
                if (lastCalibrationReadbackValid_)
                    return true;
            }
            if (elapsed < 100)
                clock_.delayMs(10);
        }
        return false;
    }
};

} // namespace dentaku::battery
