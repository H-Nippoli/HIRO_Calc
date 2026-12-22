#pragma once

#include "storage_file_time.hpp"
#include <algorithm>
#include <array>
#include <stdexcept>

namespace dentaku::storage {

enum class ExportKind { Calculation, Battery };
struct IgnoreFileTime {
    void operator()(const std::string &) const {}
};
struct ExportPaths {
    std::string final, temporary;
};
inline std::string exportDirectory(ExportKind kind, const FileTime &time) {
    return std::string(kind == ExportKind::Calculation ? "/dentaku/exports/" : "/dentaku/logs/") +
           time.day();
}
inline ExportPaths exportPaths(ExportKind kind, const FileTime &time, unsigned slot) {
    if (slot >= 1000)
        throw std::out_of_range("export filename limit");
    char suffix[16];
    std::snprintf(suffix, sizeof(suffix), "-%03u.%s", slot,
                  kind == ExportKind::Calculation ? "txt" : "csv");
    auto stem =
        kind == ExportKind::Calculation ? std::string("calculation") : std::string("battery");
    if (time.valid())
        stem += "-" + time.filenameTime();
    auto path = exportDirectory(kind, time) + "/" + stem + suffix;
    return {path, path + ".tmp"};
}
template <class FS, class Stamp = IgnoreFileTime>
void prepareExportDirectory(FS &fs, ExportKind kind, const FileTime &time, Stamp stamp = {}) {
    const std::array<std::string, 3> directories{
        "/dentaku", kind == ExportKind::Calculation ? "/dentaku/exports" : "/dentaku/logs",
        exportDirectory(kind, time)};
    for (const auto &path : directories)
        if (!fs.exists(path.c_str())) {
            if (!fs.mkdir(path.c_str()))
                throw std::runtime_error("cannot create export directory");
            stamp(path);
        }
}

// Publish only a complete, read-back-verified text file. Existing final files
// and abandoned temporary files reserve their names and are never replaced.
template <class FS, class Stamp = IgnoreFileTime>
std::string exportCalculation(FS &fs, const std::string &record, const FileTime &time,
                              Stamp stamp = {}) {
    if (record.empty() || record.size() > 512u * 1024u)
        throw std::length_error("calculation export exceeds size limit");
    prepareExportDirectory(fs, ExportKind::Calculation, time, stamp);
    for (unsigned slot = 0; slot < 1000; ++slot) {
        const auto paths = exportPaths(ExportKind::Calculation, time, slot);
        if (fs.exists(paths.final.c_str()) || fs.exists(paths.temporary.c_str()))
            continue;
        bool ownsTemp = false;
        try {
            ownsTemp = true;
            auto out = fs.open(paths.temporary.c_str(), "w");
            if (!out)
                throw std::runtime_error("cannot open calculation temporary file");
            if (out.write(reinterpret_cast<const std::uint8_t *>(record.data()), record.size()) !=
                record.size())
                throw std::runtime_error("calculation export write failed");
            out.flush();
            out.close();
            auto in = fs.open(paths.temporary.c_str(), "r");
            if (!in || static_cast<std::size_t>(in.size()) != record.size())
                throw std::runtime_error("calculation export size mismatch");
            std::array<char, 256> block{};
            for (std::size_t offset = 0; offset < record.size();) {
                const auto count = std::min(block.size(), record.size() - offset);
                if (in.readBytes(block.data(), count) != count ||
                    !std::equal(block.begin(), block.begin() + count, record.begin() + offset))
                    throw std::runtime_error("calculation export readback mismatch");
                offset += count;
            }
            in.close();
            stamp(paths.temporary);
            if (!fs.rename(paths.temporary.c_str(), paths.final.c_str()))
                throw std::runtime_error("cannot publish calculation export");
            ownsTemp = false;
            return paths.final;
        } catch (...) {
            if (ownsTemp)
                fs.remove(paths.temporary.c_str());
            throw;
        }
    }
    throw std::runtime_error("no unused calculation filename available");
}

} // namespace dentaku::storage
