#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace dentaku::flash_storage_detail {

inline bool blockByteRange(std::uint32_t lba, std::uint32_t offset, std::size_t length,
                           std::size_t blockBytes, std::uint64_t capacity, std::uint64_t &start) {
    if (!blockBytes || offset >= blockBytes || std::uint64_t(lba) > UINT64_MAX / blockBytes)
        return false;
    const std::uint64_t base = std::uint64_t(lba) * blockBytes;
    if (offset > UINT64_MAX - base)
        return false;
    start = base + offset;
    return start <= capacity && std::uint64_t(length) <= capacity - start;
}

// Apply a byte-range write to an erase-sector device. The caller supplies one
// bounded sector buffer; writes are committed sector by sector before return.
template <class ReadSector, class WriteSector>
bool updateSectors(std::uint64_t offset, const std::uint8_t *source, std::size_t length,
                   std::uint64_t capacity, std::size_t sectorBytes, std::uint8_t *scratch,
                   std::size_t scratchBytes, ReadSector readSector, WriteSector writeSector) {
    if ((!source && length) || !scratch || !sectorBytes || sectorBytes > scratchBytes ||
        offset > capacity || std::uint64_t(length) > capacity - offset)
        return false;
    if (!length)
        return true;
    const std::uint64_t first = offset / sectorBytes;
    const std::uint64_t last = (offset + length - 1) / sectorBytes;
    std::size_t copied = 0;
    for (std::uint64_t sector = first; sector <= last; ++sector) {
        const std::uint64_t base = sector * sectorBytes;
        const std::size_t within = offset > base ? std::size_t(offset - base) : 0;
        const std::size_t amount =
            (sectorBytes - within < length - copied) ? sectorBytes - within : length - copied;
        if (!readSector(base, scratch, sectorBytes))
            return false;
        for (std::size_t i = 0; i < amount; ++i)
            scratch[within + i] = source[copied + i];
        if (!writeSector(base, scratch, sectorBytes))
            return false;
        copied += amount;
    }
    return copied == length;
}

} // namespace dentaku::flash_storage_detail

#if defined(ARDUINO_ARCH_ESP32)
#include <FFat.h>
#include <esp_heap_caps.h>
#include <esp_partition.h>
#include <freertos/FreeRTOS.h>
#include <wear_levelling.h>
#include "tca8418_wire.hpp"
#include <climits>

namespace dentaku::flash_storage {

// Internal flash FAT volume. Callers must provide exclusive ownership: local
// FAT access and USB raw-block access are never active at the same time.
class Backend {
  public:
    static constexpr const char *partitionLabel = "storage";
    static constexpr const char *mountPath = "/flashcard";
    static constexpr std::size_t ioBufferBytes = 4096;

    Backend() = default;
    Backend(const Backend &) = delete;
    Backend &operator=(const Backend &) = delete;
    ~Backend() {
        stopRaw();
        endLocal();
    }

    fs::FS &filesystem() {
        return FFat;
    }

    bool mountLocal() {
        if (rawMounted_)
            return false;
        if (localMounted_)
            return true;
        const auto *part = findPartition();
        if (!part)
            return false;
        if (partitionIsBlank(*part))
            needsInitialization_ = true;
        // FFat.begin mounts WL before probing FAT; WL writes metadata on blank
        // flash or unknown data. Require a persisted trust marker first.
        if (needsInitialization_ || !trustedVolume_)
            return false;
        localMounted_ = FFat.begin(false, mountPath, 8, partitionLabel);
        return localMounted_;
    }

    void endLocal() {
        if (localMounted_)
            FFat.end();
        localMounted_ = false;
    }

    // Formatting is an explicit, destructive operation and is permitted only
    // when every byte of the labeled partition is still erased (all 0xff).
    bool initializeBlank() {
        if (localMounted_ || rawMounted_)
            return false;
        const esp_partition_t *part = findPartition();
        if (!part || !partitionIsBlank(*part))
            return false;
        localMounted_ = FFat.begin(true, mountPath, 8, partitionLabel);
        needsInitialization_ = !localMounted_;
        if (localMounted_)
            trustedVolume_ = true;
        return localMounted_;
    }

    bool needsInitialization() const {
        return needsInitialization_;
    }
    // Set from a persistent app-owned marker only after a known-good volume
    // was explicitly initialized. Never infer trust from non-blank bytes.
    void setInitialized(bool initialized) {
        trustedVolume_ = initialized;
        if (!initialized)
            needsInitialization_ = false;
    }
    bool initialized() const {
        return trustedVolume_;
    }

    bool startRaw() {
        if (rawMounted_)
            return true;
        endLocal();
        const esp_partition_t *part = findPartition();
        if (!part)
            return false;
        if (partitionIsBlank(*part))
            needsInitialization_ = true;
        if (needsInitialization_ || !trustedVolume_) {
            return false;
        }
        if (wl_mount(part, &wl_) != ESP_OK) {
            wl_ = WL_INVALID_HANDLE;
            return false;
        }
        const std::size_t sector = wl_sector_size(wl_);
        const std::size_t bytes = wl_size(wl_);
        if (!sector || sector > ioBufferBytes || sector > UINT16_MAX || !bytes || bytes % sector) {
            wl_unmount(wl_);
            wl_ = WL_INVALID_HANDLE;
            return false;
        }
        if (bytes / 512u > UINT32_MAX || bytes > static_cast<std::size_t>(INT32_MAX)) {
            wl_unmount(wl_);
            wl_ = WL_INVALID_HANDLE;
            return false;
        }
        sectorScratch_ = static_cast<std::uint8_t *>(
            heap_caps_malloc(sector, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
        if (!sectorScratch_) {
            wl_unmount(wl_);
            wl_ = WL_INVALID_HANDLE;
            return false;
        }
        capacity_ = bytes;
        sectorBytes_ = sector;
        rawMounted_ = true;
        return true;
    }

    void stopRaw() {
        if (rawMounted_)
            wl_unmount(wl_);
        if (sectorScratch_)
            heap_caps_free(sectorScratch_);
        sectorScratch_ = nullptr;
        rawMounted_ = false;
        wl_ = WL_INVALID_HANDLE;
        capacity_ = sectorBytes_ = 0;
    }

    std::uint64_t capacityBytes() const {
        return rawMounted_ ? capacity_ : 0;
    }
    std::uint64_t localCapacityBytes() const {
        return localMounted_ ? FFat.totalBytes() : 0;
    }
    std::size_t blockSizeBytes() const {
        return rawMounted_ ? sectorBytes_ : 0;
    }
    std::uint32_t blockCount() const {
        return rawMounted_ && sectorBytes_ && capacity_ / sectorBytes_ <= UINT32_MAX
                   ? static_cast<std::uint32_t>(capacity_ / sectorBytes_)
                   : 0;
    }
    bool localMounted() const {
        return localMounted_;
    }
    bool rawMounted() const {
        return rawMounted_;
    }

    bool readBytes(std::uint64_t offset, void *destination, std::size_t length) {
        if (!rawMounted_ || (!destination && length) || offset > capacity_ ||
            std::uint64_t(length) > capacity_ - offset)
            return false;
        if (!length)
            return true;
        return wl_read(wl_, static_cast<std::size_t>(offset), destination, length) == ESP_OK;
    }

    bool writeBytes(std::uint64_t offset, const void *source, std::size_t length) {
        if (!rawMounted_ || (!source && length))
            return false;
        if (!sectorScratch_)
            return false;
        // Cache-disabled flash operations must not interrupt an in-flight
        // keypad/charger transaction and turn a delayed IRQ into a bus fault.
        BoardI2cGuard peripheralGuard;
        if (!peripheralGuard)
            return false;
        const auto readSector = [this](std::uint64_t at, std::uint8_t *out, std::size_t size) {
            return wl_read(wl_, static_cast<std::size_t>(at), out, size) == ESP_OK;
        };
        const auto writeSector = [this](std::uint64_t at, const std::uint8_t *data,
                                        std::size_t size) {
            if (wl_erase_range(wl_, static_cast<std::size_t>(at), size) != ESP_OK)
                return false;
            if (wl_write(wl_, static_cast<std::size_t>(at), data, size) != ESP_OK)
                return false;
            // Never acknowledge a sector whose persisted bytes differ. Keep
            // this small buffer on the internal USB task stack, not in PSRAM.
            std::array<std::uint8_t, 128> verify{};
            for (std::size_t pos = 0; pos < size; pos += verify.size()) {
                const auto count = size - pos < verify.size() ? size - pos : verify.size();
                if (wl_read(wl_, static_cast<std::size_t>(at) + pos, verify.data(), count) !=
                    ESP_OK)
                    return false;
                for (std::size_t i = 0; i < count; ++i)
                    if (verify[i] != data[pos + i])
                        return false;
            }
            return true;
        };
        return flash_storage_detail::updateSectors(
            offset, static_cast<const std::uint8_t *>(source), length, capacity_, sectorBytes_,
            sectorScratch_, sectorBytes_, readSector, writeSector);
    }

  private:
    static const esp_partition_t *findPartition() {
        const auto *part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA,
                                                    ESP_PARTITION_SUBTYPE_DATA_FAT, partitionLabel);
        return part;
    }

    static bool partitionIsBlank(const esp_partition_t &part) {
        std::array<std::uint8_t, 512> bytes{};
        for (std::size_t offset = 0; offset < part.size; offset += bytes.size()) {
            const std::size_t count =
                part.size - offset < bytes.size() ? part.size - offset : bytes.size();
            if (esp_partition_read(&part, offset, bytes.data(), count) != ESP_OK)
                return false;
            for (std::size_t i = 0; i < count; ++i)
                if (bytes[i] != 0xff)
                    return false;
        }
        return true;
    }

    wl_handle_t wl_ = WL_INVALID_HANDLE;
    std::size_t capacity_ = 0;
    std::size_t sectorBytes_ = 0;
    std::uint8_t *sectorScratch_ = nullptr;
    bool localMounted_ = false;
    bool rawMounted_ = false;
    bool needsInitialization_ = false;
    bool trustedVolume_ = false;
};

} // namespace dentaku::flash_storage
#endif
