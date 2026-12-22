#pragma once

#include <cstddef>
#include <cstdint>

namespace dentaku::sd_diagnostics {

// Fixed-size, allocation-free snapshot of SD protocol commands. Record only
// after the underlying transaction completes to preserve its result fields.
class CommandTrace {
  public:
    static constexpr std::size_t capacity = 24;

    struct Entry {
        std::uint8_t opcode = 0;
        std::uint32_t argument = 0;
        std::uint32_t flags = 0;
        std::uint32_t response[4]{};
        std::int32_t error_field = 0;
        std::int32_t return_code = 0;
        std::uint32_t elapsed_us = 0;
    };

    bool record(std::uint8_t opcode, std::uint32_t argument, std::uint32_t flags,
                const std::uint32_t response[4], std::int32_t errorField, std::int32_t returnCode,
                std::uint32_t elapsedUs) noexcept {
        Entry *entry = nullptr;
        bool stored = true;
        if (size_ == capacity) {
            stored = false;
            if (suppressed_ != UINT32_MAX)
                ++suppressed_;
            latest_ = Entry{};
            entry = &latest_;
            hasLatest_ = true;
        } else {
            entry = &entries_[size_++];
        }
        entry->opcode = opcode;
        entry->argument = argument;
        entry->flags = flags;
        for (std::size_t i = 0; i < 4; ++i)
            entry->response[i] = response ? response[i] : 0;
        entry->error_field = errorField;
        entry->return_code = returnCode;
        entry->elapsed_us = elapsedUs;
        return stored;
    }

    void reset() noexcept {
        size_ = 0;
        suppressed_ = 0;
        latest_ = Entry{};
        hasLatest_ = false;
    }

    std::size_t size() const noexcept {
        return size_;
    }
    std::uint32_t suppressed() const noexcept {
        return suppressed_;
    }
    const Entry &operator[](std::size_t index) const noexcept {
        return entries_[index];
    }
    bool hasLatest() const noexcept {
        return hasLatest_;
    }
    const Entry &latest() const noexcept {
        return latest_;
    }

  private:
    Entry entries_[capacity]{};
    std::size_t size_ = 0;
    std::uint32_t suppressed_ = 0;
    Entry latest_{};
    bool hasLatest_ = false;
};

} // namespace dentaku::sd_diagnostics
