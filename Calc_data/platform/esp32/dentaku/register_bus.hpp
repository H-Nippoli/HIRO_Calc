#pragma once
#include <cstdint>
#include <cstddef>

namespace dentaku::i2c {
enum class RegisterBusError { None, LockBusy, InvalidLength, Transmit, ShortRead, EmptyRead };

// Keep the lock until Wire's shared RX buffer has also been consumed.
template <class Wire, class Guard> class RegisterBus {
  public:
    RegisterBus(Wire &wire, std::uint8_t address) : wire_(wire), address_(address) {}
    RegisterBusError lastError() const {
        return lastError_;
    }
    std::uint8_t lastTransmissionStatus() const {
        return lastTransmissionStatus_;
    }
    bool write(std::uint8_t reg, std::uint8_t value) {
        resetDiagnostic();
        Guard guard;
        if (!guard)
            return fail(RegisterBusError::LockBusy);
        wire_.beginTransmission(address_);
        wire_.write(reg);
        wire_.write(value);
        return finishTransmission(wire_.endTransmission());
    }
    bool read(std::uint8_t reg, std::uint8_t &value) {
        resetDiagnostic();
        Guard guard;
        if (!guard)
            return fail(RegisterBusError::LockBusy);
        wire_.beginTransmission(address_);
        wire_.write(reg);
        if (!finishTransmission(wire_.endTransmission(false)))
            return false;
        if (wire_.requestFrom(address_, std::uint8_t(1)) != 1)
            return fail(RegisterBusError::ShortRead);
        if (!wire_.available())
            return fail(RegisterBusError::EmptyRead);
        value = std::uint8_t(wire_.read());
        return true;
    }
    template <class Buffer> bool readBlock(std::uint8_t reg, Buffer &values, std::size_t count) {
        resetDiagnostic();
        if (count > 255)
            return fail(RegisterBusError::InvalidLength);
        Guard guard;
        if (!guard)
            return fail(RegisterBusError::LockBusy);
        wire_.beginTransmission(address_);
        wire_.write(reg);
        if (!finishTransmission(wire_.endTransmission(false)))
            return false;
        if (wire_.requestFrom(address_, std::uint8_t(count)) != count)
            return fail(RegisterBusError::ShortRead);
        for (std::size_t i = 0; i < count; ++i) {
            if (!wire_.available())
                return fail(RegisterBusError::EmptyRead);
            values[i] = std::uint8_t(wire_.read());
        }
        return true;
    }
    template <class Buffer>
    bool writeBlock(std::uint8_t reg, const Buffer &values, std::size_t count) {
        resetDiagnostic();
        if (count > 255)
            return fail(RegisterBusError::InvalidLength);
        Guard guard;
        if (!guard)
            return fail(RegisterBusError::LockBusy);
        wire_.beginTransmission(address_);
        wire_.write(reg);
        for (std::size_t i = 0; i < count; ++i)
            wire_.write(values[i]);
        return finishTransmission(wire_.endTransmission());
    }

  private:
    void resetDiagnostic() {
        lastError_ = RegisterBusError::None;
        lastTransmissionStatus_ = 0;
    }
    bool fail(RegisterBusError error) {
        lastError_ = error;
        return false;
    }
    bool finishTransmission(unsigned status) {
        lastTransmissionStatus_ = static_cast<std::uint8_t>(status);
        if (status != 0)
            return fail(RegisterBusError::Transmit);
        return true;
    }
    Wire &wire_;
    std::uint8_t address_;
    RegisterBusError lastError_ = RegisterBusError::None;
    std::uint8_t lastTransmissionStatus_ = 0;
};
}
