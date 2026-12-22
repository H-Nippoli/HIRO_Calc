#pragma once

#include "core/device_identity.hpp"
#include <esp_partition.h>

namespace dentaku::platform {

// Deliberately read-only. Manufacturing data is provisioned by the uploader,
// outside app/settings/storage partitions, and is never erased by firmware.
class IdentityStore {
  public:
    static constexpr std::uint32_t address = 0xC00000;
    static constexpr esp_partition_subtype_t subtype = esp_partition_subtype_t(0x40);
    IdentityStore()
        : partition_(esp_partition_find_first(ESP_PARTITION_TYPE_DATA, subtype, "identity")) {}
    std::size_t size() const {
        return partition_ && partition_->address == address &&
                       partition_->size == dentaku::identity::regionBytes
                   ? partition_->size
                   : 0;
    }
    bool read(std::size_t offset, void *data, std::size_t count) const {
        return size() && offset <= size() && count <= size() - offset &&
               esp_partition_read(partition_, offset, data, count) == ESP_OK;
    }

  private:
    const esp_partition_t *partition_ = nullptr;
};

} // namespace dentaku::platform
