// Development-only capture via Arduino's existing panic hook. Keep IDF's
// normal panic handler and all stack/watchdog protections enabled.
#include "panic_capture.hpp"
#include <esp_attr.h>

namespace {
struct Snapshot {
    uint32_t magic, pc, core, count, trace[60];
    char reason[80];
};
RTC_NOINIT_ATTR volatile Snapshot retained;
Snapshot previous{};
constexpr uint32_t magic = 0x50414e31;
void IRAM_ATTR capture(arduino_panic_info_t *info, void *) {
    retained.magic = 0;
    if (info) {
        retained.pc = reinterpret_cast<uintptr_t>(info->pc);
        retained.core = info->core;
        const unsigned count = info->backtrace_len > 60 ? 60 : info->backtrace_len;
        retained.count = count;
        for (unsigned i = 0; i < count; ++i)
            retained.trace[i] = info->backtrace[i];
        unsigned i = 0;
        if (info->reason)
            for (; i < 79 && info->reason[i]; ++i)
                retained.reason[i] = info->reason[i];
        retained.reason[i] = 0;
        retained.magic = magic;
    }
}
}
namespace dentaku::diagnostic {
void beginPanicCapture() {
    if (retained.magic == magic && retained.count <= 60) {
        previous.magic = magic;
        previous.pc = retained.pc;
        previous.core = retained.core;
        previous.count = retained.count;
        for (unsigned i = 0; i < previous.count; ++i)
            previous.trace[i] = retained.trace[i];
        for (unsigned i = 0; i < 80; ++i)
            previous.reason[i] = retained.reason[i];
        previous.reason[79] = 0;
    }
    retained.magic = 0;
    set_arduino_panic_handler(capture, nullptr);
}
void printPreviousPanic(Print &out) {
    out.printf("PREVIOUS_PANIC valid=%u pc=0x%08x core=%u reason=%s\n",
               unsigned(previous.magic == magic), unsigned(previous.pc), unsigned(previous.core),
               previous.reason);
    if (previous.magic == magic) {
        out.print("PREVIOUS_TRACE");
        for (unsigned i = 0; i < previous.count; ++i)
            out.printf(" 0x%08x", unsigned(previous.trace[i]));
        out.println();
    }
}
}
