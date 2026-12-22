#pragma once

#include <cstddef>
#include <cstdint>

namespace dentaku::storage {

enum class WriteProbeStage : std::uint8_t {
    None,
    ExistsCheck,
    Create,
    InitialWrite,
    InitialFlush,
    InitialClose,
    InitialOpen,
    InitialVerify,
    PatchOpen,
    PatchSeek,
    PatchWrite,
    PatchFlush,
    PatchClose,
    FinalOpen,
    FinalVerify,
    Cleanup
};

struct WriteProbeResult {
    WriteProbeStage stage{WriteProbeStage::None};
    bool verified{false};
    bool removed{false};
    std::size_t bytes{0};
    std::uint32_t expectedCrc{0};
    std::uint32_t actualCrc{0};
};

constexpr std::size_t kWriteProbeBytes = 8193;
constexpr std::size_t kWriteProbeChunkBytes = 512;
constexpr std::size_t kWriteProbePatchOffset = 509;
constexpr std::size_t kWriteProbePatchBytes = 37;

constexpr std::uint8_t writeProbePattern(std::size_t index) {
    return static_cast<std::uint8_t>((index * 37u + (index >> 3u) * 11u + 0x5au) & 0xffu);
}

constexpr std::uint8_t writeProbePatchedPattern(std::size_t index) {
    return index >= kWriteProbePatchOffset && index < kWriteProbePatchOffset + kWriteProbePatchBytes
               ? static_cast<std::uint8_t>(writeProbePattern(index) ^ 0xa5u)
               : writeProbePattern(index);
}

template <class Fs> WriteProbeResult runWriteProbe(Fs &fs, const char *path) {
    WriteProbeResult result{};
    if (fs.exists(path)) {
        result.stage = WriteProbeStage::ExistsCheck;
        return result;
    }

    std::uint8_t buffer[kWriteProbeChunkBytes];
    auto crcByte = [](std::uint32_t crc, std::uint8_t value) {
        crc ^= value;
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = (crc >> 1u) ^ (0xedb88320u & (0u - (crc & 1u)));
        return crc;
    };
    std::uint32_t expected = 0xffffffffu;
    for (std::size_t i = 0; i < kWriteProbeBytes; ++i)
        expected = crcByte(expected, writeProbePatchedPattern(i));
    result.expectedCrc = expected ^ 0xffffffffu;

    auto file = fs.open(path, "w");
    if (!file) {
        result.stage = WriteProbeStage::Create;
        return result;
    }
    result.stage = WriteProbeStage::InitialWrite;
    for (std::size_t offset = 0; offset < kWriteProbeBytes;) {
        const std::size_t count = (kWriteProbeBytes - offset < sizeof(buffer))
                                      ? kWriteProbeBytes - offset
                                      : sizeof(buffer);
        for (std::size_t i = 0; i < count; ++i)
            buffer[i] = writeProbePattern(offset + i);
        if (file.write(buffer, count) != count) {
            file.close();
            return result;
        }
        offset += count;
        result.bytes = offset;
    }
    result.stage = WriteProbeStage::InitialFlush;
    file.flush();
    result.stage = WriteProbeStage::InitialClose;
    file.close();

    auto verify = [&](const char *mode, bool patched) -> bool {
        auto input = fs.open(path, mode);
        if (!input)
            return false;
        result.stage = patched ? WriteProbeStage::FinalVerify : WriteProbeStage::InitialVerify;
        const std::size_t size = input.size();
        if (size != kWriteProbeBytes) {
            input.close();
            return false;
        }
        std::uint32_t crc = 0xffffffffu;
        std::size_t offset = 0;
        while (offset < kWriteProbeBytes) {
            const std::size_t count = (kWriteProbeBytes - offset < sizeof(buffer))
                                          ? kWriteProbeBytes - offset
                                          : sizeof(buffer);
            if (input.read(buffer, count) != count) {
                input.close();
                return false;
            }
            for (std::size_t i = 0; i < count; ++i) {
                const std::uint8_t expectedByte =
                    patched ? writeProbePatchedPattern(offset + i) : writeProbePattern(offset + i);
                if (buffer[i] != expectedByte) {
                    input.close();
                    return false;
                }
                crc = crcByte(crc, buffer[i]);
            }
            offset += count;
        }
        input.close();
        result.actualCrc = crc ^ 0xffffffffu;
        return true;
    };

    result.stage = WriteProbeStage::InitialOpen;
    if (!verify("r", false))
        return result;

    result.stage = WriteProbeStage::PatchOpen;
    auto patch = fs.open(path, "r+");
    if (!patch)
        return result;
    result.stage = WriteProbeStage::PatchSeek;
    if (!patch.seek(kWriteProbePatchOffset)) {
        patch.close();
        return result;
    }
    result.stage = WriteProbeStage::PatchWrite;
    for (std::size_t i = 0; i < kWriteProbePatchBytes; ++i)
        buffer[i] =
            static_cast<std::uint8_t>(writeProbePattern(kWriteProbePatchOffset + i) ^ 0xa5u);
    if (patch.write(buffer, kWriteProbePatchBytes) != kWriteProbePatchBytes) {
        patch.close();
        return result;
    }
    result.stage = WriteProbeStage::PatchFlush;
    patch.flush();
    result.stage = WriteProbeStage::PatchClose;
    patch.close();

    result.stage = WriteProbeStage::FinalOpen;
    if (!verify("r", true) || result.actualCrc != result.expectedCrc)
        return result;
    result.verified = true;
    result.stage = WriteProbeStage::Cleanup;
    result.removed = fs.remove(path);
    return result;
}

} // namespace dentaku::storage
