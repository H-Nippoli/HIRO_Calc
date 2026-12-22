#pragma once

#include <array>
#include <cstdint>

namespace dentaku::platform {

// Match Arduino's S2/S3 MAC serial convention explicitly on P4 too. Its
// Arduino 3.3.12 default is "0", which is shared by every P4 calculator.
constexpr std::array<char, 13> usbSerialFromMac(const std::array<std::uint8_t, 6> &mac) {
    constexpr char hex[] = "0123456789ABCDEF";
    std::array<char, 13> serial{};
    for (unsigned i = 0; i < mac.size(); ++i) {
        serial[2 * i] = hex[mac[i] >> 4u];
        serial[2 * i + 1] = hex[mac[i] & 0x0fu];
    }
    return serial;
}

} // namespace dentaku::platform
