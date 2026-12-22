#pragma once

#include <Preferences.h>
#include <esp_partition.h>
#include <esp_rom_crc.h>
#include <nvs_flash.h>

#include <array>
#include <cstddef>
#include <cstdint>

namespace dentaku::platform {

// Owns the dedicated named-memory NVS partition. This class never erases or
// formats flash; unfamiliar/corrupt data causes begin() to fail closed.
class NamedMemoryStore {
  public:
    static constexpr const char *partitionLabel = "namedmem";
    static constexpr const char *nameSpace = "dentaku_mem";
    static constexpr std::uint32_t partitionAddress = 0xBF0000;
    static constexpr std::size_t partitionBytes = 0x10000;

    bool begin() {
        if (ready_)
            return true;
        ready_ = false;
        error_ = "not started";
        const esp_partition_t *part = esp_partition_find_first(
            ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_NVS, partitionLabel);
        if (!part || part->address != partitionAddress || part->size != partitionBytes) {
            error_ = "namedmem partition missing or has unexpected type, address, or size";
            return false;
        }
        if (!contentsAreRecognizedNvs(*part)) {
            error_ = "namedmem contains non-erased or unrecognized NVS data";
            return false;
        }
        const esp_err_t init = nvs_flash_init_partition(partitionLabel);
        if (init != ESP_OK) {
            error_ = "nvs_flash_init_partition(namedmem) failed";
            errorCode_ = init;
            return false;
        }
        if (!preferences_.begin(nameSpace, false, partitionLabel)) {
            error_ = "Preferences.begin(namedmem) failed";
            return false;
        }
        ready_ = true;
        error_ = "";
        errorCode_ = ESP_OK;
        return true;
    }

    bool ready() const {
        return ready_;
    }
    const char *error() const {
        return error_;
    }
    esp_err_t errorCode() const {
        return errorCode_;
    }
    Preferences &preferences() {
        return preferences_;
    }

  private:
    // Match IDF's NVS page header. IDF treats an erased header as an empty
    // page only when the entire 4 KiB sector is erased; CRC-protected ACTIVE,
    // FULL and FREEING headers are recognized as existing NVS pages.
    struct PageHeader {
        std::uint32_t state;
        std::uint32_t sequence;
        std::uint8_t version;
        std::uint8_t reserved[19];
        std::uint32_t crc;
    };
    static_assert(sizeof(PageHeader) == 32, "IDF NVS page header layout changed");

    static constexpr std::uint32_t pageBytes = 4096;
    static constexpr std::uint32_t pageUninitialized = 0xffffffffu;
    static constexpr std::uint32_t pageActive = 0xfffffffeu;
    static constexpr std::uint32_t pageFull = 0xfffffffcu;
    static constexpr std::uint32_t pageFreeing = 0xfffffff8u;
    static constexpr std::uint8_t nvsVersion = 0xfeu;

    static std::uint32_t nvsHeaderCrc(const PageHeader &header) {
        // Match IDF Page::Header::calculateCrc32() exactly. The ROM routine
        // complements the supplied seed internally and complements its result.
        return esp_rom_crc32_le(0xffffffffu,
                                reinterpret_cast<const std::uint8_t *>(&header.sequence), 24);
    }

    static bool pageIsErased(const esp_partition_t &part, std::uint32_t offset) {
        std::array<std::uint8_t, 128> buffer{};
        for (std::uint32_t pos = 0; pos < pageBytes; pos += buffer.size()) {
            if (esp_partition_read(&part, offset + pos, buffer.data(), buffer.size()) != ESP_OK)
                return false;
            for (std::uint8_t byte : buffer)
                if (byte != 0xffu)
                    return false;
        }
        return true;
    }

    static bool contentsAreRecognizedNvs(const esp_partition_t &part) {
        for (std::uint32_t offset = 0; offset < partitionBytes; offset += pageBytes) {
            PageHeader header{};
            if (esp_partition_read(&part, offset, &header, sizeof(header)) != ESP_OK)
                return false;
            if (header.state == pageUninitialized) {
                if (!pageIsErased(part, offset))
                    return false;
                continue;
            }
            if ((header.state != pageActive && header.state != pageFull &&
                 header.state != pageFreeing) ||
                header.version != nvsVersion || header.crc != nvsHeaderCrc(header))
                return false;
        }
        return true;
    }

    Preferences preferences_;
    bool ready_ = false;
    const char *error_ = "not started";
    esp_err_t errorCode_ = ESP_OK;
};

} // namespace dentaku::platform
