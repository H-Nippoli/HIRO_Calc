#pragma once

#include <cstdint>

namespace dentaku::usb {

// SCSI opcodes from SPC: SYNCHRONIZE CACHE(10) and SYNCHRONIZE CACHE(16).
// The storage callbacks complete writes synchronously, so there is no volatile
// write cache left to flush when either command arrives.
constexpr bool isSynchronizeCacheCommand(const std::uint8_t *cdb) {
    return cdb && (cdb[0] == 0x35 || cdb[0] == 0x91);
}

} // namespace dentaku::usb

// Read-only snapshot of recent MSC SCSI callback traffic. age=0 is newest;
// result is 0 for passed and -1 for failed. Returns false if that age is not
// currently present or a concurrent write is still being published.
extern "C" std::uint32_t dentaku_usb_msc_scsi_event_count();
extern "C" bool dentaku_usb_msc_scsi_get_event(std::uint32_t age, std::uint32_t *sequence,
                                               std::uint8_t *lun, std::uint8_t *opcode,
                                               std::int8_t *result);
