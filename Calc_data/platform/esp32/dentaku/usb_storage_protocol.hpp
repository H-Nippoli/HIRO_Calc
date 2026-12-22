#pragma once
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <limits>
namespace dentaku::usb {
class StorageSession {
  public:
    bool connected = false, active = false, ejected = false, failed = false, releasing = false;
    void connection(bool next) {
        if (next == connected)
            return;
        if (active)
            releasing = true;
        connected = next;
        ejected = failed = false;
    }
    bool wantsHost() const {
        return connected && !ejected && !failed && !releasing;
    }
    // Export permission gates acquisition only. It must never revoke a mounted
    // host filesystem: release still requires eject or a real disconnect.
    bool enter(bool idle, bool card, bool exportEnabled = true) {
        if (!exportEnabled || !wantsHost() || active || !idle || !card)
            return false;
        active = true;
        return true;
    }
    void eject() {
        ejected = true;
    }
    bool needsRelease() const {
        return active && !wantsHost();
    }
    void released() {
        active = false;
        releasing = false;
    }
};
// One DMA sector suffices even for partial MSC writes. Never allocate per request.
template <class Storage>
int32_t transferBlocks(Storage &disk, std::uint64_t sectors, std::uint32_t lba,
                       std::uint32_t offset, void *buffer, std::uint32_t bytes, bool write,
                       std::uint8_t *scratch) {
    const std::uint64_t start = std::uint64_t(lba) * 512 + offset;
    if (!buffer || !scratch || bytes > std::uint32_t(std::numeric_limits<int32_t>::max()) ||
        sectors > std::numeric_limits<std::uint64_t>::max() / 512 || start > sectors * 512 ||
        bytes > sectors * 512 - start)
        return -1;
    auto *data = static_cast<std::uint8_t *>(buffer);
    std::uint32_t done = 0;
    while (done < bytes) {
        const auto position = start + done, sector = position / 512;
        const unsigned inside = unsigned(position % 512),
                       count = std::min<std::uint32_t>(512 - inside, bytes - done);
        if (!write || inside || count != 512)
            if (!disk.read(sector, scratch))
                return -1;
        if (write) {
            std::memcpy(scratch + inside, data + done, count);
            if (!disk.write(sector, scratch))
                return -1;
        } else
            std::memcpy(data + done, scratch + inside, count);
        done += count;
    }
    return int32_t(done);
}
} // namespace dentaku::usb
