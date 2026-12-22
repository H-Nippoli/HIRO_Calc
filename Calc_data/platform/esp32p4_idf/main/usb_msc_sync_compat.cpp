#include "usb_msc_sync_compat.hpp"

#include <cstdint>
#include <atomic>

namespace {
constexpr std::uint32_t eventCapacity = 16;
struct EventSlot {
    std::atomic<std::uint32_t> sequence{0};
    std::atomic<std::uint32_t> packed{0};
};
std::atomic<std::uint32_t> nextEvent{0};
EventSlot events[eventCapacity];

void recordEvent(std::uint8_t lun, std::uint8_t opcode, std::int32_t result) {
    const std::uint32_t sequence = nextEvent.fetch_add(1, std::memory_order_relaxed);
    const std::uint32_t packed =
        std::uint32_t(opcode) | (std::uint32_t(lun) << 8) |
        (std::uint32_t(static_cast<std::uint8_t>(result < 0 ? -1 : 0)) << 16);
    EventSlot &slot = events[sequence % eventCapacity];
    // Invalidate a reused slot before changing its payload. Sequentially
    // consistent slot accesses let readers reject an overlapping overwrite.
    slot.sequence.store(0);
    slot.packed.store(packed);
    slot.sequence.store(sequence + 1);
}
}

extern "C" std::uint32_t dentaku_usb_msc_scsi_event_count() {
    return nextEvent.load(std::memory_order_acquire);
}

extern "C" bool dentaku_usb_msc_scsi_get_event(std::uint32_t age, std::uint32_t *sequenceOut,
                                               std::uint8_t *lunOut, std::uint8_t *opcodeOut,
                                               std::int8_t *resultOut) {
    if (!sequenceOut || !lunOut || !opcodeOut || !resultOut)
        return false;
    const std::uint32_t end = nextEvent.load(std::memory_order_acquire);
    const std::uint32_t available = end < eventCapacity ? end : eventCapacity;
    if (age >= available)
        return false;
    const std::uint32_t sequence = end - 1 - age;
    const EventSlot &slot = events[sequence % eventCapacity];
    if (slot.sequence.load() != sequence + 1)
        return false;
    const std::uint32_t packed = slot.packed.load();
    if (slot.sequence.load() != sequence + 1)
        return false;
    *sequenceOut = sequence;
    *opcodeOut = static_cast<std::uint8_t>(packed);
    *lunOut = static_cast<std::uint8_t>(packed >> 8);
    *resultOut = static_cast<std::int8_t>(packed >> 16);
    return true;
}

extern "C" int32_t __real_tud_msc_scsi_cb(uint8_t lun, uint8_t const scsi_cmd[16], void *buffer,
                                          uint16_t bufsize);
extern "C" bool tud_msc_test_unit_ready_cb(uint8_t lun);

extern "C" int32_t __wrap_tud_msc_scsi_cb(uint8_t lun, uint8_t const scsi_cmd[16], void *buffer,
                                          uint16_t bufsize) {
    if (lun == 0 && dentaku::usb::isSynchronizeCacheCommand(scsi_cmd) &&
        tud_msc_test_unit_ready_cb(lun)) {
        recordEvent(lun, scsi_cmd[0], 0);
        return 0;
    }
    const int32_t result = __real_tud_msc_scsi_cb(lun, scsi_cmd, buffer, bufsize);
    recordEvent(lun, scsi_cmd ? scsi_cmd[0] : 0xff, result);
    return result;
}
