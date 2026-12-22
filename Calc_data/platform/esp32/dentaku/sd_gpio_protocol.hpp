#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace dentaku::sd_diagnostics {

// Return the seven CRC bits used by SD native command and response frames.
constexpr std::uint8_t sdCrc7(const std::uint8_t *data, std::size_t size) {
    std::uint8_t crc = 0;
    for (std::size_t i = 0; i < size; ++i) {
        for (unsigned bit = 0; bit < 8; ++bit) {
            const bool input = ((data[i] >> (7u - bit)) & 1u) != 0;
            const bool feedback = ((crc >> 6u) & 1u) != 0;
            crc = static_cast<std::uint8_t>((crc << 1u) & 0x7fu);
            if (input != feedback)
                crc ^= 0x09u;
        }
    }
    return crc;
}

constexpr std::array<std::uint8_t, 6> commandFrame(std::uint8_t index, std::uint32_t argument) {
    const std::array<std::uint8_t, 5> body = {
        static_cast<std::uint8_t>(0x40u | (index & 0x3fu)),
        static_cast<std::uint8_t>(argument >> 24u),
        static_cast<std::uint8_t>(argument >> 16u),
        static_cast<std::uint8_t>(argument >> 8u),
        static_cast<std::uint8_t>(argument),
    };
    return {{body[0], body[1], body[2], body[3], body[4],
             static_cast<std::uint8_t>((sdCrc7(body.data(), body.size()) << 1u) | 1u)}};
}

struct NativeResponse {
    bool received = false;
    std::array<std::uint8_t, 6> bytes{};
    unsigned waitClocks = 0;
};

// clockRead() advances one clock and returns the CMD line sampled on its rising edge.
// waitClocks counts idle-high clocks before the response start bit.
template <class ClockRead>
NativeResponse readNativeResponse(ClockRead clockRead, unsigned maxWaitClocks = 64) {
    NativeResponse response{};
    bool startSeen = false;
    while (response.waitClocks < maxWaitClocks) {
        if (clockRead()) {
            ++response.waitClocks;
        } else {
            startSeen = true;
            break;
        }
    }
    if (!startSeen)
        return response;

    response.received = true;
    for (unsigned bitIndex = 1; bitIndex < 48; ++bitIndex) {
        if (clockRead()) {
            response.bytes[bitIndex / 8u] |=
                static_cast<std::uint8_t>(1u << (7u - (bitIndex % 8u)));
        }
    }
    return response;
}

// Read several possible CMD response pins on the same clock edge. Channel i
// uses bit i from clockReadMask(); a set bit means that channel sampled high.
// This is useful when comparing candidate response pins without advancing the
// card by a separate clock for each pin.
template <std::size_t Channels, class ClockReadMask>
std::array<NativeResponse, Channels> readNativeResponses(ClockReadMask clockReadMask,
                                                         unsigned maxWaitClocks = 64) {
    static_assert(Channels > 0, "at least one native response channel is required");
    static_assert(Channels <= sizeof(unsigned) * 8,
                  "channel count must fit in the sampled unsigned mask");

    std::array<NativeResponse, Channels> responses{};
    std::array<unsigned, Channels> bitsRead{};
    std::array<bool, Channels> finished{};
    std::size_t remaining = Channels;

    while (remaining != 0) {
        unsigned samples = 0;
        bool needClock = false;
        for (std::size_t channel = 0; channel < Channels; ++channel) {
            if (finished[channel])
                continue;
            const auto &response = responses[channel];
            if (!response.received) {
                if (response.waitClocks >= maxWaitClocks) {
                    finished[channel] = true;
                    --remaining;
                } else {
                    needClock = true;
                }
            } else if (bitsRead[channel] == 48) {
                finished[channel] = true;
                --remaining;
            } else {
                needClock = true;
            }
        }
        if (!needClock)
            break;
        samples = static_cast<unsigned>(clockReadMask());

        for (std::size_t channel = 0; channel < Channels; ++channel) {
            if (finished[channel])
                continue;
            auto &response = responses[channel];
            const bool high = (samples & (1u << channel)) != 0;
            if (!response.received) {
                if (!high) {
                    response.received = true;
                    bitsRead[channel] = 1; // The start bit is response bit zero.
                } else {
                    ++response.waitClocks;
                    if (response.waitClocks == maxWaitClocks) {
                        finished[channel] = true;
                        --remaining;
                    }
                }
            } else {
                const unsigned bitIndex = bitsRead[channel]++;
                if (high) {
                    response.bytes[bitIndex / 8u] |=
                        static_cast<std::uint8_t>(1u << (7u - (bitIndex % 8u)));
                }
                if (bitsRead[channel] == 48) {
                    finished[channel] = true;
                    --remaining;
                }
            }
        }
    }
    return responses;
}

constexpr bool validateNativeResponse(const NativeResponse &response,
                                      std::uint8_t expectedCommand) {
    if (!response.received)
        return false;
    if ((response.bytes[0] & 0xc0u) != 0)
        return false;
    if ((response.bytes[0] & 0x3fu) != (expectedCommand & 0x3fu))
        return false;
    if ((response.bytes[5] & 0x01u) == 0)
        return false;
    return (response.bytes[5] >> 1u) == sdCrc7(response.bytes.data(), 5);
}

constexpr std::uint32_t responsePayload(const NativeResponse &response) {
    return (static_cast<std::uint32_t>(response.bytes[1]) << 24u) |
           (static_cast<std::uint32_t>(response.bytes[2]) << 16u) |
           (static_cast<std::uint32_t>(response.bytes[3]) << 8u) |
           static_cast<std::uint32_t>(response.bytes[4]);
}

struct SpiEchoResponse {
    bool received = false;
    std::uint8_t status = 0xff;
    std::array<std::uint8_t, 4> payload{};
    unsigned waitBytes = 0;
};

struct SpiStatusResponse {
    bool received = false;
    std::uint8_t status = 0xff;
    unsigned waitBytes = 0;
};

// readByte() clocks one SPI byte and returns the sampled value. R1 is the
// first byte whose MSB is clear; waitBytes counts preceding bytes discarded.
template <class ReadByte>
SpiStatusResponse readSpiStatusResponse(ReadByte readByte, unsigned maxWaitBytes = 16) {
    SpiStatusResponse response{};
    while (response.waitBytes < maxWaitBytes) {
        const std::uint8_t byte = static_cast<std::uint8_t>(readByte());
        if ((byte & 0x80u) == 0) {
            response.received = true;
            response.status = byte;
            break;
        }
        ++response.waitBytes;
    }
    return response;
}

// readByte() clocks one SPI byte and returns the sampled value. This parser only
// reads an already-issued CMD8 response; it does not send commands or change mode.
template <class ReadByte>
SpiEchoResponse readSpiEchoResponse(ReadByte readByte, unsigned maxWaitBytes = 16) {
    SpiEchoResponse response{};
    while (response.waitBytes < maxWaitBytes) {
        const std::uint8_t byte = static_cast<std::uint8_t>(readByte());
        if ((byte & 0x80u) == 0) {
            response.received = true;
            response.status = byte;
            break;
        }
        ++response.waitBytes;
    }
    if (!response.received || (response.status & 0xfeu) != 0)
        return response;
    for (std::size_t i = 0; i < response.payload.size(); ++i)
        response.payload[i] = static_cast<std::uint8_t>(readByte());
    return response;
}

constexpr bool validateSpiEchoResponse(const SpiEchoResponse &response, std::uint32_t argument) {
    if (!response.received || (response.status & 0xfeu) != 0)
        return false;
    const std::uint32_t payload = (static_cast<std::uint32_t>(response.payload[0]) << 24u) |
                                  (static_cast<std::uint32_t>(response.payload[1]) << 16u) |
                                  (static_cast<std::uint32_t>(response.payload[2]) << 8u) |
                                  static_cast<std::uint32_t>(response.payload[3]);
    return payload == argument;
}

} // namespace dentaku::sd_diagnostics
