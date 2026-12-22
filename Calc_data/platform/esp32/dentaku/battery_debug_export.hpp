#pragma once

#include "battery_debug.hpp"
#include "storage_export.hpp"
#include <algorithm>
#include <array>
#include <stdexcept>

namespace dentaku::battery::debug {

// Writes only names reserved for this exporter. A completed file is published
// only after its contents have been read back and compared byte for byte.
template <class FS, class Stamp = dentaku::storage::IgnoreFileTime>
std::string exportCsv(FS &fs, const Logger &logger, const dentaku::storage::FileTime &time = {},
                      Stamp stamp = {}) {
    if (logger.size() == 0)
        throw std::runtime_error("battery log is empty");
    constexpr std::size_t maxBytes = 64u * 1024u;
    dentaku::storage::prepareExportDirectory(fs, dentaku::storage::ExportKind::Battery, time,
                                             stamp);
    for (unsigned slot = 0; slot < 1000; ++slot) {
        const auto paths =
            dentaku::storage::exportPaths(dentaku::storage::ExportKind::Battery, time, slot);
        const auto &finalPath = paths.final;
        const auto &tempPath = paths.temporary;
        if (fs.exists(finalPath.c_str()) || fs.exists(tempPath.c_str()))
            continue;
        bool ownsTemp = false;
        try {
            ownsTemp = true;
            auto out = fs.open(tempPath.c_str(), "w");
            if (!out)
                throw std::runtime_error("cannot open battery log temporary file");
            std::size_t expected = 0;
            auto write = [&](const std::string &line) {
                if (expected + line.size() + 1 > maxBytes)
                    throw std::runtime_error("battery log exceeds size limit");
                const auto count =
                    out.write(reinterpret_cast<const std::uint8_t *>(line.data()), line.size());
                if (count != line.size())
                    throw std::runtime_error("battery log write failed");
                const std::uint8_t newline = '\n';
                if (out.write(&newline, 1) != 1)
                    throw std::runtime_error("battery log write failed");
                expected += line.size() + 1;
            };
            write(Logger::csvHeader());
            for (std::size_t age = logger.size(); age > 0; --age) {
                const auto *sample = logger.newest(age - 1);
                if (!sample)
                    throw std::runtime_error("battery log ring changed during export");
                write(Logger::csvRow(*sample));
            }
            out.flush();
            out.close();
            auto in = fs.open(tempPath.c_str(), "r");
            if (!in)
                throw std::runtime_error("cannot reopen battery log temporary file");
            if (static_cast<std::size_t>(in.size()) != expected) {
                in.close();
                throw std::runtime_error("battery log readback size mismatch");
            }
            std::array<std::uint8_t, 256> expectedBlock{}, actualBlock{};
            std::size_t remaining = expected;
            // Compare against a bounded reconstruction of the exact CSV stream.
            std::size_t rowAge = logger.size();
            std::string current = std::string(Logger::csvHeader()) + "\n";
            std::size_t currentOffset = 0;
            while (remaining) {
                const auto amount = std::min(remaining, expectedBlock.size());
                std::size_t filled = 0;
                while (filled < amount) {
                    if (currentOffset == current.size()) {
                        if (rowAge == 0)
                            throw std::runtime_error("battery log reconstruction ended early");
                        current = Logger::csvRow(*logger.newest(rowAge - 1)) + "\n";
                        --rowAge;
                        currentOffset = 0;
                    }
                    const auto part = std::min(amount - filled, current.size() - currentOffset);
                    std::copy_n(
                        reinterpret_cast<const std::uint8_t *>(current.data() + currentOffset),
                        part, expectedBlock.data() + filled);
                    currentOffset += part;
                    filled += part;
                }
                if (in.readBytes(reinterpret_cast<char *>(actualBlock.data()), amount) != amount)
                    throw std::runtime_error("battery log readback failed");
                if (!std::equal(expectedBlock.begin(), expectedBlock.begin() + amount,
                                actualBlock.begin()))
                    throw std::runtime_error("battery log readback mismatch");
                remaining -= amount;
            }
            in.close();
            stamp(tempPath);
            if (!fs.rename(tempPath.c_str(), finalPath.c_str()))
                throw std::runtime_error("cannot publish battery log");
            ownsTemp = false;
            return finalPath;
        } catch (...) {
            if (ownsTemp)
                fs.remove(tempPath.c_str());
            throw;
        }
    }
    throw std::runtime_error("no unused battery log filename available");
}

} // namespace dentaku::battery::debug
