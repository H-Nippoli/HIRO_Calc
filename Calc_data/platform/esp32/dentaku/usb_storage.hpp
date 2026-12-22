#pragma once
#include "board_config.hpp"
#include "flash_storage.hpp"
#include "usb_storage_protocol.hpp"
#include "sd_mount_policy.hpp"
#include "sd_bus_config.hpp"
#include <Arduino.h>
#include <USB.h>
#include <USBMSC.h>
#include <sdmmc_cmd.h>
#include <driver/sdmmc_host.h>
#include <freertos/semphr.h>
#include <atomic>
#include <climits>
namespace dentaku::usb {
class SdUsbStorage {
  public:
    StorageSession session;
    void attachFlash(dentaku::flash_storage::Backend &backend) {
        flash_ = &backend;
    }
    bool setSource(bool internalFlash) {
        if (session.active || rawReady_)
            return false;
        if (internalFlash && !flash_)
            return false;
        if (selectedInternal_ != internalFlash) {
            session.ejected = false;
            session.failed = false;
            session.releasing = false;
        }
        selectedInternal_ = internalFlash;
        return true;
    }
    bool internalSelected() const {
        return selectedInternal_;
    }
    bool setSdProfile(dentaku::storage::SdMountProfile profile) {
        if (session.active || rawReady_ || (profile.width != 1 && profile.width != 4) ||
            !profile.clockKHz)
            return false;
        sdProfile_ = profile;
        return true;
    }
    bool begin() {
        instance_ = this;
        mutex_ = xSemaphoreCreateMutex();
        if (!mutex_)
            return false;
        msc_.vendorID("Dentaku");
        msc_.productID("Storage");
        msc_.productRevision("1.0");
        msc_.onRead(readCallback);
        msc_.onWrite(writeCallback);
        msc_.onStartStop(startStop);
        msc_.isWritable(true);
        msc_.mediaPresent(false);
        USB.onEvent(usbEvent);
        return msc_.begin(1, 512);
    }
    void observe(bool vbus = true) {
        const auto revision = connectionRevision_.load();
        const bool connected = vbus && connected_.load();
        // A full unplug/replug can happen between two UI iterations.
        if (revision != observedRevision_ && connected && session.connected)
            session.connection(false);
        observedRevision_ = revision;
        session.connection(connected);
        if (ejected_.exchange(false))
            session.eject();
        if (ioFailed_.exchange(false))
            session.failed = true;
    }
    bool startCard() {
        if (!mutex_ || xSemaphoreTake(mutex_, pdMS_TO_TICKS(100)) != pdTRUE)
            return false;
        if (selectedInternal_) {
            msc_.mediaPresent(false);
            bool ok = flash_ && flash_->startRaw();
            const auto blocks = ok ? flash_->blockCount() : 0;
            const auto blockBytes = ok ? flash_->blockSizeBytes() : 0;
            ok = ok && blocks != 0 && blockBytes != 0 && blockBytes <= UINT16_MAX;
            if (ok)
                ok = msc_.begin(blocks, uint16_t(blockBytes));
            if (ok) {
                rawReady_ = true;
                msc_.isWritable(true);
                msc_.mediaPresent(true);
            } else if (flash_)
                flash_->stopRaw();
            xSemaphoreGive(mutex_);
            return ok;
        }
        const auto bus = dentaku::storage::makeSdBusConfig(
            {board::sdClock, board::sdCommand, board::sdD0, board::sdD1, board::sdD2, board::sdD3},
            sdProfile_.width, sdProfile_.clockKHz);
        auto host = bus.host;
        const auto &slot = bus.slot;
        // External 3.3V SD supply on both boards; no P4 internal LDO selection.
        card_ = {};
        bool ok = sdmmc_host_init() == ESP_OK;
        hostInitialized_ = ok;
        ok = ok && sdmmc_host_init_slot(host.slot, &slot) == ESP_OK &&
             sdmmc_card_init(&host, &card_) == ESP_OK;
        ok = ok && card_.csd.sector_size == 512 && card_.csd.capacity > 0 &&
             card_.csd.capacity <= UINT32_MAX;
        if (ok)
            ok = msc_.begin(uint32_t(card_.csd.capacity), 512);
        if (ok) {
            rawReady_ = true;
            msc_.isWritable(true);
            msc_.mediaPresent(true);
        } else if (hostInitialized_) {
            sdmmc_host_deinit();
            hostInitialized_ = false;
        }
        xSemaphoreGive(mutex_);
        return ok;
    }
    bool stopCard() {
        rawReady_ = false;
        msc_.mediaPresent(false);
        if (!mutex_ || xSemaphoreTake(mutex_, pdMS_TO_TICKS(100)) != pdTRUE)
            return false;
        if (selectedInternal_) {
            if (flash_)
                flash_->stopRaw();
        } else if (hostInitialized_) {
            sdmmc_host_deinit();
            hostInitialized_ = false;
        }
        xSemaphoreGive(mutex_);
        return true;
    }
    bool ready() const {
        return rawReady_.load();
    }
    uint32_t reads() const {
        return reads_.load();
    }
    uint32_t writes() const {
        return writes_.load();
    }
    uint32_t errors() const {
        return errors_.load();
    }
    // Prototype diagnostics use the same lock and bounds as MSC transfers.
    bool diagnosticRead(uint32_t lba, uint32_t offset, void *buffer, uint32_t bytes) {
        return transfer(lba, offset, buffer, bytes, false) == static_cast<int32_t>(bytes);
    }

  private:
    USBMSC msc_;
    SemaphoreHandle_t mutex_ = nullptr;
    sdmmc_card_t card_{};
    alignas(64) std::uint8_t scratch_[512]{};
    bool hostInitialized_ = false;
    dentaku::storage::SdMountProfile sdProfile_{4, unsigned(board::sdClockKHz)};
    dentaku::flash_storage::Backend *flash_ = nullptr;
    bool selectedInternal_ = false;
    std::atomic<bool> connected_{false}, ejected_{false}, rawReady_{false}, ioFailed_{false};
    std::atomic<uint32_t> reads_{0}, writes_{0}, errors_{0};
    std::atomic<uint32_t> connectionRevision_{0};
    uint32_t observedRevision_ = 0;
    inline static SdUsbStorage *instance_ = nullptr;
    static void usbEvent(void *, esp_event_base_t base, int32_t event, void *) {
        if (!instance_ || base != ARDUINO_USB_EVENTS)
            return;
        if (event == ARDUINO_USB_STARTED_EVENT) {
            instance_->connected_ = true;
            ++instance_->connectionRevision_;
        }
        if (event == ARDUINO_USB_STOPPED_EVENT) {
            instance_->rawReady_ = false;
            instance_->connected_ = false;
            ++instance_->connectionRevision_;
        }
        // USB suspend alone must not return a still-mounted host volume to FAT.
    }
    static bool startStop(uint8_t, bool start, bool eject) {
        if (instance_ && !start && eject) {
            instance_->rawReady_ = false;
            instance_->ejected_ = true;
        }
        return true;
    }
    bool read(uint64_t sector, uint8_t *buffer) {
        return sdmmc_read_sectors(&card_, buffer, sector, 1) == ESP_OK;
    }
    bool write(uint64_t sector, uint8_t *buffer) {
        return sdmmc_write_sectors(&card_, buffer, sector, 1) == ESP_OK;
    }
    int32_t transfer(uint32_t lba, uint32_t offset, void *buffer, uint32_t bytes, bool write) {
        if (!rawReady_ || xSemaphoreTake(mutex_, pdMS_TO_TICKS(1000)) != pdTRUE)
            return -1;
        int32_t result = -1;
        if (rawReady_ && selectedInternal_) {
            const std::uint64_t capacity = flash_ ? flash_->capacityBytes() : 0;
            std::uint64_t start = 0;
            if (flash_ && buffer && bytes <= std::uint32_t(INT32_MAX) &&
                flash_storage_detail::blockByteRange(lba, offset, bytes, flash_->blockSizeBytes(),
                                                     capacity, start)) {
                const bool ok = write ? flash_->writeBytes(start, buffer, bytes)
                                      : flash_->readBytes(start, buffer, bytes);
                if (ok)
                    result = static_cast<int32_t>(bytes);
            }
        } else if (rawReady_ && (board::sdDetect < 0 || digitalRead(board::sdDetect) == LOW)) {
            result = transferBlocks(*this, card_.csd.capacity, lba, offset, buffer, bytes, write,
                                    scratch_);
        }
        if (result < 0) {
            ++errors_;
            ioFailed_ = true;
            rawReady_ = false;
        } else if (write)
            ++writes_;
        else
            ++reads_;
        xSemaphoreGive(mutex_);
        return result;
    }
    static int32_t readCallback(uint32_t lba, uint32_t offset, void *buffer, uint32_t bytes) {
        return instance_ ? instance_->transfer(lba, offset, buffer, bytes, false) : -1;
    }
    static int32_t writeCallback(uint32_t lba, uint32_t offset, uint8_t *buffer, uint32_t bytes) {
        return instance_ ? instance_->transfer(lba, offset, buffer, bytes, true) : -1;
    }
    template <class Storage>
    friend int32_t transferBlocks(Storage &, std::uint64_t, std::uint32_t, std::uint32_t, void *,
                                  std::uint32_t, bool, std::uint8_t *);
};
} // namespace dentaku::usb
