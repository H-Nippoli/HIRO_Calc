#pragma once
#include <cstdint>
#include <cstddef>

namespace dentaku::usb {
// VBUS detection is separate from host configuration and CDC's DTR signal.
// A charger-only cable must never be mistaken for an enumerated USB host.
// knownAdapter is an explicit user selection of a 5V >=500mA supply,
// never inferred from missing USB enumeration.
class Link {
  public:
    void begin(bool present, std::uint32_t now) {
        present_ = sample_ = present;
        changed_ = now;
    }
    bool sample(bool present, std::uint32_t now) {
        if (present != sample_) {
            sample_ = present;
            changed_ = now;
        }
        if (sample_ != present_ && std::uint32_t(now - changed_) >= 20) {
            present_ = sample_;
            return true;
        }
        return false;
    }
    bool present() const {
        return present_;
    }
    bool canCharge(bool configured, bool suspended, bool stopping,
                   bool knownAdapter = false) const {
        return present_ && (configured || knownAdapter) && !suspended && !stopping;
    }

  private:
    bool present_ = false, sample_ = false;
    std::uint32_t changed_ = 0;
};
enum class LineResult { None, Command, Overflow };
// Bit 0 of the session word marks dropped bytes. Other bits identify a new
// connection/buffer boundary. Both are published together by the USB task.
class LineReader {
  public:
    LineReader(char *buffer, std::size_t capacity) : buffer_(buffer), capacity_(capacity) {}
    void session(std::uint32_t word) {
        if (word != session_) {
            session_ = word;
            length_ = 0;
            overflow_ = word & 1;
        }
    }
    LineResult push(char c, std::uint32_t word) {
        session(word);
        if (c == '\r')
            return LineResult::None;
        if (c == '\n') {
            if (capacity_)
                buffer_[length_] = 0;
            const auto result = overflow_ ? LineResult::Overflow
                                : length_ ? LineResult::Command
                                          : LineResult::None;
            length_ = 0;
            overflow_ = false;
            return result;
        }
        if (length_ + 1 < capacity_)
            buffer_[length_++] = c;
        else
            overflow_ = true;
        return LineResult::None;
    }

  private:
    char *buffer_;
    std::size_t capacity_, length_ = 0;
    std::uint32_t session_ = 0;
    bool overflow_ = false;
};
} // namespace dentaku::usb
