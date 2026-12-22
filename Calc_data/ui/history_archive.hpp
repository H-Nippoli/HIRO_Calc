#pragma once
#include "calculator_shell.hpp"
#include <array>
#include <functional>
#include <limits>
#include <stdexcept>
namespace dentaku::ui {
// Record data, offset index and alternating checksummed commit slots. A partial
// write cannot publish a new history count; the previous commit remains usable.
class HistoryArchive {
  public:
    struct Files {
        std::function<std::size_t(const std::string &)> size;
        std::function<void(const std::string &, std::size_t, void *, std::size_t)> read;
        std::function<void(const std::string &, std::size_t, const void *, std::size_t)> write;
    };
    explicit HistoryArchive(Files files, std::string base = "/dentaku/history")
        : files_(std::move(files)), base_(std::move(base)), data(base_ + ".records"),
          index(base_ + ".offsets") {}
    std::size_t count() const {
        return count_;
    }
    void open() {
        bool found = false;
        std::size_t best = 0;
        std::uint64_t end = 0;
        for (unsigned slot = 0; slot < 2; ++slot)
            try {
                std::array<unsigned char, 24> b{};
                files_.read(state(slot), 0, b.data(), b.size());
                if (std::string(reinterpret_cast<char *>(b.data()), 4) != "DHS1" ||
                    get(b.data() + 20, 4) != crc(b.data(), 20))
                    continue;
                auto count = get(b.data() + 4, 8), tail = get(b.data() + 12, 8);
                if (count > files_.size(index) / 8 || tail > files_.size(data) ||
                    count > std::numeric_limits<std::size_t>::max())
                    continue;
                if (count) {
                    auto offset = offsetAt(std::size_t(count) - 1);
                    auto entry = readRecord(offset, tail, std::size_t(count) - 1, false, true);
                    (void)entry;
                }
                if (!found || count > best) {
                    found = true;
                    best = std::size_t(count);
                    end = tail;
                }
            } catch (const std::exception &) {
            }
        if (!found) {
            if (files_.size(data) || files_.size(index))
                throw std::runtime_error("SD history commit is invalid; files preserved");
            commit(0, 0);
        }
        count_ = best;
        committedEnd_ = end;
    }
    HistoryEntry at(std::size_t newestIndex, bool parameters = true) const {
        if (newestIndex >= count_)
            throw std::out_of_range("SD history reference outside archive");
        return readRecord(offsetAt(count_ - newestIndex - 1), committedEnd_,
                          count_ - newestIndex - 1, parameters);
    }
    void append(const HistoryEntry &entry) {
        const auto length = entry.input.size() + entry.result.size() + entry.conditions.size() +
                            entry.parameters.size();
        if (length > 524288 - 44)
            throw std::length_error("SD history record exceeds 512 KiB");
        std::vector<unsigned char> b(44 + length);
        std::copy_n("DHR4", 4, b.begin());
        put(b.data() + 4, entry.input.size(), 4);
        put(b.data() + 8, entry.result.size(), 4);
        put(b.data() + 12, entry.conditions.size(), 4);
        put(b.data() + 16, entry.parameters.size(), 4);
        put(b.data() + 20, count_, 8);
        put(b.data() + 28, static_cast<std::uint64_t>(entry.timestampUtc), 8);
        put(b.data() + 36, static_cast<std::uint16_t>(entry.timezoneOffsetMinutes), 2);
        auto p = b.begin() + 44;
        p = std::copy(entry.input.begin(), entry.input.end(), p);
        p = std::copy(entry.result.begin(), entry.result.end(), p);
        p = std::copy(entry.conditions.begin(), entry.conditions.end(), p);
        std::copy(entry.parameters.begin(), entry.parameters.end(), p);
        put(b.data() + 40, recordCrc(b, 40, 44), 4);
        const auto offset = files_.size(data);
        if (offset > std::numeric_limits<std::size_t>::max() - b.size() ||
            count_ >= std::numeric_limits<std::size_t>::max() / 8)
            throw std::length_error("SD history file size limit reached");
        files_.write(data, offset, b.data(), b.size());
        readRecord(offset, offset + b.size(), count_, false, true);
        std::array<unsigned char, 8> position{};
        put(position.data(), offset, 8);
        files_.write(index, count_ * 8, position.data(), position.size());
        if (offsetAt(count_) != offset)
            throw std::runtime_error("SD history index verification failed");
        commit(count_ + 1, offset + b.size());
        ++count_;
        committedEnd_ = offset + b.size();
    }

  private:
    Files files_;
    std::size_t count_ = 0;
    std::uint64_t committedEnd_ = 0;
    std::string base_, data, index;
    std::string state(unsigned slot) const {
        return base_ + ".commit" + std::to_string(slot);
    }
    static void put(unsigned char *p, std::uint64_t n, unsigned count) {
        for (unsigned i = 0; i < count; ++i) {
            p[i] = n & 255;
            n >>= 8;
        }
    }
    static std::uint64_t get(const unsigned char *p, unsigned count) {
        std::uint64_t n = 0;
        for (unsigned i = count; i > 0; --i)
            n = (n << 8) | p[i - 1];
        return n;
    }
    static std::uint32_t crc(const unsigned char *p, std::size_t size,
                             std::uint32_t value = 0xffffffffu) {
        for (std::size_t i = 0; i < size; ++i) {
            value ^= p[i];
            for (unsigned k = 0; k < 8; ++k)
                value = (value >> 1) ^ ((value & 1) ? 0xedb88320u : 0);
        }
        return value;
    }
    static std::uint32_t recordCrc(const std::vector<unsigned char> &b, std::size_t prefix,
                                   std::size_t payload) {
        return crc(b.data() + payload, b.size() - payload, crc(b.data(), prefix));
    }
    std::size_t offsetAt(std::size_t i) const {
        if (i > std::numeric_limits<std::size_t>::max() / 8)
            throw std::out_of_range("SD history index too large");
        std::array<unsigned char, 8> b{};
        files_.read(index, i * 8, b.data(), b.size());
        auto offset = get(b.data(), 8);
        if (offset > std::numeric_limits<std::size_t>::max())
            throw std::out_of_range("SD history offset too large");
        return std::size_t(offset);
    }
    HistoryEntry readRecord(std::size_t offset, std::uint64_t end, std::size_t sequence,
                            bool parameters = true, bool validateOnly = false) const {
        std::array<unsigned char, 44> head{};
        if (offset > end || end - offset < 32)
            throw std::runtime_error("Incomplete SD history record");
        files_.read(data, offset, head.data(), 32);
        const auto magic = std::string(reinterpret_cast<char *>(head.data()), 4);
        const bool legacy = magic == "DHR3";
        const std::size_t headerSize = legacy ? 32 : 44;
        if (!legacy && magic != "DHR4")
            throw std::runtime_error("Invalid SD history header");
        if (!legacy) {
            if (end - offset < 44)
                throw std::runtime_error("Incomplete SD history record");
            files_.read(data, offset + 32, head.data() + 32, 12);
        }
        auto a = get(head.data() + 4, 4), b = get(head.data() + 8, 4), c = get(head.data() + 12, 4),
             d = get(head.data() + 16, 4), length = a + b + c + d;
        if (length > 524288 - headerSize || length > end - offset - headerSize)
            throw std::runtime_error("Invalid SD history length");
        std::array<unsigned char, 512> block{};
        auto checksum = crc(head.data(), legacy ? 28 : 40);
        for (std::uint64_t done = 0; done < length;) {
            auto size = std::size_t(std::min<std::uint64_t>(block.size(), length - done));
            files_.read(data, offset + headerSize + done, block.data(), size);
            checksum = crc(block.data(), size, checksum);
            done += size;
        }
        if (get(head.data() + 20, 8) != sequence ||
            get(head.data() + (legacy ? 28 : 40), 4) != checksum)
            throw std::runtime_error("SD history checksum mismatch");
        if (validateOnly)
            return {};
        auto field = [&](std::size_t start, std::size_t size) {
            std::string text(size, '\0');
            if (size)
                files_.read(data, offset + headerSize + start, text.data(), size);
            return text;
        };
        HistoryEntry entry{field(0, a), field(a, b), field(a + b, c),
                           parameters ? field(a + b + c, d) : ""};
        if (!legacy) {
            entry.timestampUtc = static_cast<std::int64_t>(get(head.data() + 28, 8));
            entry.timezoneOffsetMinutes = static_cast<std::int16_t>(get(head.data() + 36, 2));
        }
        return entry;
    }
    void commit(std::size_t count, std::uint64_t end) {
        std::array<unsigned char, 24> b{};
        std::copy_n("DHS1", 4, b.begin());
        put(b.data() + 4, count, 8);
        put(b.data() + 12, end, 8);
        put(b.data() + 20, crc(b.data(), 20), 4);
        const auto name = state(unsigned(count % 2));
        files_.write(name, 0, b.data(), b.size());
        std::array<unsigned char, 24> check{};
        files_.read(name, 0, check.data(), check.size());
        if (b != check)
            throw std::runtime_error("SD history commit verification failed");
    }
};
}
