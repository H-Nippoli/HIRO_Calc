#pragma once
#include <limits>
#include <new>
#include <vector>
#if defined(ARDUINO_ARCH_ESP32)
#include <esp_heap_caps.h>
#endif

namespace dentaku::graph {
// Long-lived drawing buffers use PSRAM on the supported boards, leaving internal
// RAM available for worker stacks and transient CAS allocations.
template <class T> class DrawingAllocator {
  public:
    using value_type = T;
    DrawingAllocator() = default;
    template <class U> DrawingAllocator(const DrawingAllocator<U> &) noexcept {}
    T *allocate(std::size_t n) {
        if (n > std::numeric_limits<std::size_t>::max() / sizeof(T))
            throw std::bad_alloc();
#if defined(ARDUINO_ARCH_ESP32)
        auto memory = heap_caps_malloc(n * sizeof(T), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!memory)
            throw std::bad_alloc();
        return static_cast<T *>(memory);
#else
        return static_cast<T *>(::operator new(n * sizeof(T)));
#endif
    }
    void deallocate(T *memory, std::size_t) noexcept {
#if defined(ARDUINO_ARCH_ESP32)
        heap_caps_free(memory);
#else
        ::operator delete(memory);
#endif
    }
    template <class U> bool operator==(const DrawingAllocator<U> &) const noexcept {
        return true;
    }
    template <class U> bool operator!=(const DrawingAllocator<U> &) const noexcept {
        return false;
    }
};
template <class T> using DrawingBuffer = std::vector<T, DrawingAllocator<T>>;
}
