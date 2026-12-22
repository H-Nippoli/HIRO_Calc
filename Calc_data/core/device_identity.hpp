#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

namespace dentaku::identity {

inline constexpr std::size_t regionBytes = 64 * 1024;
inline constexpr std::size_t copyBytes = 96;
inline constexpr std::array<std::size_t, 2> copyOffsets{{0, 4096}};

struct Record {
    std::string lot;
    std::array<std::uint8_t, 16> serial{};
    bool operator==(const Record &other) const {
        return lot == other.lot && serial == other.serial;
    }
};

enum class State { Ready, Created, Recovered, Invalid, Unavailable, Unassigned };

struct Identity {
    Record record;
    State state = State::Unavailable;
    bool valid() const {
        return state == State::Ready || state == State::Created || state == State::Recovered;
    }
};

namespace detail {
inline bool validLot(const std::string &lot) {
    if (lot.empty() || lot.size() > 23)
        return false;
    for (unsigned char c : lot)
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
              c == '-' || c == '_'))
            return false;
    return true;
}

inline std::uint32_t crc32(const std::uint8_t *data, std::size_t size) {
    std::uint32_t crc = 0xFFFFFFFFu;
    for (std::size_t i = 0; i < size; ++i) {
        crc ^= data[i];
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ ((crc & 1u) ? 0xEDB88320u : 0u);
    }
    return crc ^ 0xFFFFFFFFu;
}

inline bool encode(const Record &record, std::array<std::uint8_t, copyBytes> &bytes) {
    if (!validLot(record.lot))
        return false;
    bytes.fill(0);
    bytes[0] = 'D';
    bytes[1] = 'I';
    bytes[2] = 'D';
    bytes[3] = '1';
    bytes[4] = 1;
    bytes[5] = static_cast<std::uint8_t>(record.lot.size());
    for (std::size_t i = 0; i < record.lot.size(); ++i)
        bytes[8 + i] = static_cast<std::uint8_t>(record.lot[i]);
    for (std::size_t i = 0; i < record.serial.size(); ++i)
        bytes[32 + i] = record.serial[i];
    const std::uint32_t crc = crc32(bytes.data(), 92);
    for (unsigned i = 0; i < 4; ++i)
        bytes[92 + i] = static_cast<std::uint8_t>(crc >> (i * 8));
    return true;
}

inline bool decode(const std::array<std::uint8_t, copyBytes> &bytes, Record &record) {
    if (bytes[0] != 'D' || bytes[1] != 'I' || bytes[2] != 'D' || bytes[3] != '1' || bytes[4] != 1 ||
        bytes[5] == 0 || bytes[5] > 23 || bytes[6] != 0 || bytes[7] != 0)
        return false;
    for (std::size_t i = 8 + bytes[5]; i < 31; ++i)
        if (bytes[i] != 0)
            return false;
    if (bytes[31] != 0)
        return false;
    for (std::size_t i = 48; i < 92; ++i)
        if (bytes[i] != 0)
            return false;
    const std::uint32_t expected = crc32(bytes.data(), 92);
    std::uint32_t actual = 0;
    for (unsigned i = 0; i < 4; ++i)
        actual |= std::uint32_t(bytes[92 + i]) << (i * 8);
    if (actual != expected)
        return false;
    record.lot.assign(reinterpret_cast<const char *>(bytes.data() + 8), bytes[5]);
    if (!validLot(record.lot))
        return false;
    for (std::size_t i = 0; i < record.serial.size(); ++i)
        record.serial[i] = bytes[32 + i];
    if ((record.serial[6] & 0xF0) != 0x40 || (record.serial[8] & 0xC0) != 0x80)
        return false;
    return true;
}
} // namespace detail

inline std::string displayNumber(const Record &record) {
    static constexpr char hex[] = "0123456789ABCDEF";
    std::string out = "DNT-";
    out.reserve(36);
    for (std::uint8_t byte : record.serial) {
        out.push_back(hex[byte >> 4]);
        out.push_back(hex[byte & 0x0F]);
    }
    return out;
}

template <typename Store> Identity readIdentity(Store &store) {
    if (store.size() != regionBytes)
        return {{}, State::Unavailable};

    std::array<std::uint8_t, copyBytes> raw[2]{};
    Record records[2];
    bool good[2]{};
    for (unsigned i = 0; i < 2; ++i) {
        if (!store.read(copyOffsets[i], raw[i].data(), raw[i].size()))
            return {{}, State::Unavailable};
        good[i] = detail::decode(raw[i], records[i]);
    }
    if (good[0] && good[1]) {
        if (!(records[0] == records[1]))
            return {{}, State::Invalid};
        return {records[0], State::Ready};
    }
    if (good[0])
        return {records[0], State::Recovered};
    if (good[1])
        return {records[1], State::Recovered};

    std::array<std::uint8_t, 256> chunk{};
    bool blank = true;
    for (std::size_t offset = 0; offset < regionBytes; offset += chunk.size()) {
        if (!store.read(offset, chunk.data(), chunk.size()))
            return {{}, State::Unavailable};
        for (std::uint8_t byte : chunk)
            if (byte != 0xFF)
                blank = false;
    }
    return blank ? Identity{{}, State::Unassigned} : Identity{{}, State::Invalid};
}

template <typename Store, typename Random>
Identity loadOrCreate(Store &store, const std::string &defaultLot, Random &&random) {
    Identity existing = readIdentity(store);
    if (existing.state != State::Unassigned)
        return existing;
    if (!detail::validLot(defaultLot))
        return {{}, State::Invalid};

    Record record;
    record.lot = defaultLot;
    if (!random(record.serial))
        return {{}, State::Unavailable};
    bool allZero = true, allFF = true;
    for (std::uint8_t byte : record.serial) {
        allZero &= byte == 0;
        allFF &= byte == 0xFF;
    }
    if (allZero || allFF)
        return {{}, State::Invalid};
    record.serial[6] = static_cast<std::uint8_t>((record.serial[6] & 0x0F) | 0x40);
    record.serial[8] = static_cast<std::uint8_t>((record.serial[8] & 0x3F) | 0x80);

    std::array<std::uint8_t, copyBytes> encoded{};
    if (!detail::encode(record, encoded))
        return {{}, State::Invalid};
    if (!store.write(copyOffsets[0], encoded.data(), encoded.size()))
        return {{}, State::Invalid};
    std::array<std::uint8_t, copyBytes> verify{};
    Record decoded;
    if (!store.read(copyOffsets[0], verify.data(), verify.size()))
        return {{}, State::Unavailable};
    if (verify != encoded || !detail::decode(verify, decoded) || !(decoded == record))
        return {{}, State::Invalid};

    if (!store.write(copyOffsets[1], encoded.data(), encoded.size()))
        return {record, State::Recovered};
    verify.fill(0);
    if (!store.read(copyOffsets[1], verify.data(), verify.size()) || verify != encoded ||
        !detail::decode(verify, decoded) || !(decoded == record))
        return {record, State::Recovered};
    return {record, State::Created};
}

} // namespace dentaku::identity
