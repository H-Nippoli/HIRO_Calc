#pragma once

#include <stddef.h>
#include <stdint.h>

#include <algorithm>
#include <array>

namespace dentaku::gif {

// A deliberately bounded GIF89a decoder for small UI animations. Storage for
// the composited RGB565 image and disposal-3 backup belongs to the caller.
class AnimationDecoder {
  public:
    using Read = bool (*)(void *context, uint32_t offset, uint8_t *out, size_t size);
    using Service = void (*)(void *context);

    static constexpr uint32_t kMaxFileBytes = 2u * 1024u * 1024u;
    static constexpr uint16_t kMaxWidth = 480;
    static constexpr uint16_t kMaxHeight = 320;
    static constexpr uint32_t kMaxCanvasPixels = uint32_t(kMaxWidth) * kMaxHeight;
    static constexpr uint16_t kMaxFrames = 1024;
    static constexpr uint16_t kMinimumDelayCs = 2; // 20 ms
    static constexpr size_t kBackupPixels = kMaxCanvasPixels;

    enum class Status : uint8_t {
        Ready,
        Frame,
        Finished,
        InvalidArgument,
        IoError,
        Malformed,
        Truncated,
        TooLarge,
        InvalidLzw,
        FrameLimit,
        BufferTooSmall,
    };

    struct FrameInfo {
        uint16_t delayCs = kMinimumDelayCs;
        uint16_t frameNumber = 0;
        bool hasFrame = false;
    };

    AnimationDecoder(Read read, void *readContext, uint32_t fileBytes, uint16_t *canvas,
                     size_t canvasPixels, uint16_t *backup, size_t backupPixels,
                     Service service = nullptr, void *serviceContext = nullptr)
        : read_(read), readContext_(readContext), fileBytes_(fileBytes), canvas_(canvas),
          canvasPixels_(canvasPixels), backup_(backup), backupPixels_(backupPixels),
          service_(service), serviceContext_(serviceContext) {}

    Status begin() {
        resetState();
        if (!read_ || !canvas_ || !backup_ || fileBytes_ == 0)
            return status_ = Status::InvalidArgument;
        if (fileBytes_ > kMaxFileBytes)
            return status_ = Status::TooLarge;
        uint8_t sig[6];
        if (!readExact(0, sig, sizeof(sig)))
            return status_;
        if (!((sig[0] == 'G' && sig[1] == 'I' && sig[2] == 'F' &&
               ((sig[3] == '8' && (sig[4] == '7' || sig[4] == '9') && sig[5] == 'a')))))
            return status_ = Status::Malformed;
        uint8_t lsd[7];
        if (!readExact(6, lsd, sizeof(lsd)))
            return status_;
        width_ = le16(lsd);
        height_ = le16(lsd + 2);
        if (width_ == 0 || height_ == 0 || width_ > kMaxWidth || height_ > kMaxHeight)
            return status_ = Status::TooLarge;
        const uint32_t pixels = uint32_t(width_) * height_;
        if (canvasPixels_ < pixels || backupPixels_ < pixels)
            return status_ = Status::BufferTooSmall;
        backgroundIndex_ = lsd[5];
        const uint8_t packed = lsd[4];
        offset_ = 13;
        if (packed & 0x80) {
            const uint16_t count = uint16_t(1u << ((packed & 7u) + 1u));
            if (!readPalette(count, globalPalette_))
                return status_;
            globalPaletteCount_ = count;
        }
        background_ =
            (backgroundIndex_ < globalPaletteCount_) ? rgb565(globalPalette_[backgroundIndex_]) : 0;
        std::fill(canvas_, canvas_ + pixels, background_);
        return status_ = Status::Ready;
    }

    // Decode at most one image frame. A Service callback is called every 256
    // decoded pixels so the application can service battery/USB work.
    Status nextFrame(FrameInfo &info) {
        info = FrameInfo{};
        if (status_ != Status::Ready && status_ != Status::Frame)
            return status_;
        if (finished_)
            return status_ = Status::Finished;
        if (!applyPreviousDisposal())
            return status_;
        while (offset_ < fileBytes_) {
            uint8_t marker;
            if (!readByte(offset_++, marker))
                return status_;
            if (marker == 0x3b) {
                finished_ = true;
                return status_ = Status::Finished;
            }
            if (marker == 0x21) {
                if (!readExtension())
                    return status_;
                continue;
            }
            if (marker != 0x2c)
                return status_ = Status::Malformed;
            if (frameCount_ >= kMaxFrames)
                return status_ = Status::FrameLimit;
            const uint16_t frameDelay = gce_.delay;
            if (!decodeImage())
                return status_;
            info.delayCs = static_cast<uint16_t>(std::max<uint16_t>(kMinimumDelayCs, frameDelay));
            info.frameNumber = ++frameCount_;
            info.hasFrame = true;
            status_ = Status::Frame;
            return status_;
        }
        return status_ = Status::Truncated;
    }

    uint16_t width() const {
        return width_;
    }
    uint16_t height() const {
        return height_;
    }
    uint16_t frameCount() const {
        return frameCount_;
    }
    Status status() const {
        return status_;
    }
    bool finished() const {
        return finished_;
    }

  private:
    struct Color {
        uint8_t r = 0, g = 0, b = 0;
    };
    struct Gce {
        uint8_t disposal = 0;
        uint16_t delay = kMinimumDelayCs;
        int16_t transparent = -1;
    };

    static uint16_t le16(const uint8_t *p) {
        return uint16_t(p[0]) | (uint16_t(p[1]) << 8);
    }
    static uint16_t rgb565(Color c) {
        return uint16_t(((uint16_t(c.r) & 0xf8u) << 8) | ((uint16_t(c.g) & 0xfcu) << 3) |
                        (c.b >> 3));
    }

    void resetState() {
        offset_ = 0;
        width_ = height_ = 0;
        frameCount_ = 0;
        finished_ = false;
        status_ = Status::Ready;
        globalPaletteCount_ = 0;
        gce_ = Gce{};
        previousValid_ = false;
        previousDisposal_ = 0;
        previousClearToTransparent_ = false;
        skippedBytes_ = 0;
    }

    bool fail(Status s) {
        status_ = s;
        return false;
    }
    bool readExact(uint32_t at, uint8_t *out, size_t n) {
        if (uint64_t(at) + n > fileBytes_)
            return fail(Status::Truncated);
        if (!read_(readContext_, at, out, n))
            return fail(Status::IoError);
        return true;
    }
    bool readByte(uint32_t at, uint8_t &v) {
        return readExact(at, &v, 1);
    }

    bool readPalette(uint16_t count, std::array<Color, 256> &out) {
        uint8_t bytes[768];
        if (!readExact(offset_, bytes, size_t(count) * 3))
            return false;
        for (uint16_t i = 0; i < count; ++i)
            out[i] = Color{bytes[3 * i], bytes[3 * i + 1], bytes[3 * i + 2]};
        offset_ += uint32_t(count) * 3u;
        return true;
    }

    bool skipSubBlocks() {
        for (;;) {
            uint8_t n;
            if (!readByte(offset_++, n))
                return false;
            if (!n)
                return true;
            if (uint64_t(offset_) + n > fileBytes_)
                return fail(Status::Truncated);
            offset_ += n;
            serviceSkippedBytes(n);
        }
    }

    void serviceSkippedBytes(uint32_t count) {
        skippedBytes_ += count;
        while (skippedBytes_ >= 1024) {
            skippedBytes_ -= 1024;
            if (service_)
                service_(serviceContext_);
        }
    }

    bool readExtension() {
        uint8_t label;
        if (!readByte(offset_++, label))
            return false;
        if (label == 0xf9) {
            uint8_t blockSize, bytes[4], terminator;
            if (!readByte(offset_++, blockSize))
                return false;
            if (blockSize != 4)
                return fail(Status::Malformed);
            if (!readExact(offset_, bytes, 4))
                return false;
            offset_ += 4;
            if (!readByte(offset_++, terminator))
                return false;
            if (terminator != 0)
                return fail(Status::Malformed);
            gce_.disposal = (bytes[0] >> 2) & 7u;
            if (gce_.disposal > 3)
                return fail(Status::Malformed);
            gce_.delay = le16(bytes + 1);
            gce_.transparent = (bytes[0] & 1) ? bytes[3] : -1;
            return true;
        }
        if (label == 0x01) { // Plain text extension: consume its fixed header and data.
            uint8_t n;
            if (!readByte(offset_++, n))
                return false;
            if (uint64_t(offset_) + n > fileBytes_)
                return fail(Status::Truncated);
            offset_ += n;
            if (!skipSubBlocks())
                return false;
            // Plain text is a graphic rendering block; this decoder skips its
            // pixels, but its one-shot control extension must still be consumed.
            gce_ = Gce{};
            return true;
        }
        return skipSubBlocks();
    }

    bool applyPreviousDisposal() {
        if (!previousValid_)
            return true;
        if (previousDisposal_ == 2) {
            const uint16_t fill = previousClearToTransparent_ ? 0 : background_;
            for (uint16_t y = 0; y < previousH_; ++y) {
                const uint16_t cy = uint16_t(previousY_ + y);
                for (uint16_t x = 0; x < previousW_; ++x)
                    canvas_[size_t(cy) * width_ + previousX_ + x] = fill;
            }
        } else if (previousDisposal_ == 3) {
            for (uint16_t y = 0; y < previousH_; ++y) {
                const uint16_t cy = uint16_t(previousY_ + y);
                for (uint16_t x = 0; x < previousW_; ++x) {
                    canvas_[size_t(cy) * width_ + previousX_ + x] =
                        backup_[size_t(y) * previousW_ + x];
                }
            }
        }
        previousValid_ = false;
        return true;
    }

    bool decodeImage() {
        uint8_t desc[9];
        if (!readExact(offset_, desc, sizeof(desc)))
            return false;
        offset_ += 9;
        const uint16_t x = le16(desc), y = le16(desc + 2), w = le16(desc + 4), h = le16(desc + 6);
        if (!w || !h || w > kMaxWidth || h > kMaxHeight || uint32_t(w) * h > kMaxCanvasPixels)
            return fail(Status::TooLarge);
        // GIF frames may extend outside the logical screen; clip them safely.
        const uint8_t packed = desc[8];
        const bool interlaced = (packed & 0x40u) != 0;
        std::array<Color, 256> localPalette{};
        const Color *palette = globalPalette_.data();
        uint16_t paletteCount = globalPaletteCount_;
        if (packed & 0x80u) {
            paletteCount = uint16_t(1u << ((packed & 7u) + 1u));
            if (!readPalette(paletteCount, localPalette))
                return false;
            palette = localPalette.data();
        }
        if (!paletteCount)
            return fail(Status::Malformed);
        uint8_t minCodeSize;
        if (!readByte(offset_++, minCodeSize))
            return false;
        if (minCodeSize < 2 || minCodeSize > 8)
            return fail(Status::InvalidLzw);

        const uint16_t clippedX = x < width_ ? x : width_;
        const uint16_t clippedY = y < height_ ? y : height_;
        const uint16_t clippedW =
            x < width_ ? static_cast<uint16_t>(std::min<uint32_t>(w, width_ - x)) : 0;
        const uint16_t clippedH =
            y < height_ ? static_cast<uint16_t>(std::min<uint32_t>(h, height_ - y)) : 0;
        if (gce_.disposal == 3) {
            if (backupPixels_ < size_t(clippedW) * clippedH)
                return fail(Status::BufferTooSmall);
            for (uint16_t py = 0; py < clippedH; ++py)
                for (uint16_t px = 0; px < clippedW; ++px)
                    backup_[size_t(py) * clippedW + px] =
                        canvas_[size_t(clippedY + py) * width_ + clippedX + px];
        }
        LzwInput input{this};
        input.reset(offset_);
        const uint16_t clear = uint16_t(1u << minCodeSize);
        const uint16_t end = clear + 1;
        uint16_t next = end + 1;
        uint8_t codeSize = minCodeSize + 1;
        auto &prefix = lzwPrefix_;
        auto &suffix = lzwSuffix_;
        auto &stack = lzwStack_;
        for (uint16_t i = 0; i < clear; ++i) {
            prefix[i] = 0xffffu;
            suffix[i] = uint8_t(i);
        }
        bool sawClear = false, sawEnd = false, haveOld = false;
        uint16_t old = 0;
        uint8_t first = 0;
        uint32_t decoded = 0;
        uint16_t row = 0, col = 0;
        for (;;) {
            uint16_t code;
            if (!input.readCode(codeSize, code))
                return status_ == Status::Ready ? fail(Status::Truncated) : false;
            if (code == clear) {
                sawClear = true;
                codeSize = minCodeSize + 1;
                next = end + 1;
                haveOld = false;
                continue;
            }
            if (!sawClear)
                return fail(Status::InvalidLzw);
            if (code == end) {
                sawEnd = true;
                break;
            }
            if (code > next || code >= 4096 || (!haveOld && code >= clear))
                return fail(Status::InvalidLzw);
            uint16_t walk = code;
            size_t top = 0;
            if (code == next) {
                if (!haveOld || top >= 4095)
                    return fail(Status::InvalidLzw);
                stack[top++] = first;
                walk = old;
            }
            while (walk >= clear) {
                if (walk >= next || top >= 4095)
                    return fail(Status::InvalidLzw);
                stack[top++] = suffix[walk];
                walk = prefix[walk];
                if (walk == 0xffffu)
                    return fail(Status::InvalidLzw);
            }
            first = suffix[walk];
            stack[top++] = first;
            while (top) {
                const uint8_t index = stack[--top];
                if (index >= paletteCount)
                    return fail(Status::InvalidLzw);
                if (decoded >= uint32_t(w) * h)
                    return fail(Status::InvalidLzw);
                uint16_t dx = col, dy = row;
                if (interlaced) {
                    // Interlace pass starts/strides: (0,8), (4,8), (2,4), (1,2).
                    if (!mapInterlacedRow(row, h, dy))
                        return fail(Status::InvalidLzw);
                }
                const uint32_t cx = uint32_t(x) + dx, cy = uint32_t(y) + dy;
                if (index != gce_.transparent && cx < width_ && cy < height_)
                    canvas_[size_t(cy) * width_ + cx] = rgb565(palette[index]);
                if (++col == w) {
                    col = 0;
                    ++row;
                    if (row > h)
                        return fail(Status::InvalidLzw);
                }
                ++decoded;
                if (service_ && (decoded & 255u) == 0)
                    service_(serviceContext_);
            }
            if (haveOld && next < 4096) {
                prefix[next] = old;
                suffix[next] = first;
                ++next;
                if (next == (1u << codeSize) && codeSize < 12)
                    ++codeSize;
            }
            old = code;
            haveOld = true;
        }
        if (!sawEnd || decoded != uint32_t(w) * h || col != 0 || row != h)
            return fail(Status::InvalidLzw);
        if (!input.finishBlocks())
            return status_ == Status::Ready ? fail(Status::Truncated) : false;
        offset_ = input.offsetAfterTerminator();
        previousX_ = clippedX;
        previousY_ = clippedY;
        previousW_ = clippedW;
        previousH_ = clippedH;
        previousDisposal_ = gce_.disposal;
        previousClearToTransparent_ = gce_.transparent >= 0 && gce_.transparent < paletteCount &&
                                      rgb565(palette[gce_.transparent]) == background_;
        previousValid_ = true;
        gce_ = Gce{};
        return true;
    }

    static bool mapInterlacedRow(uint16_t ordinal, uint16_t height, uint16_t &out) {
        static constexpr uint8_t starts[4] = {0, 4, 2, 1};
        static constexpr uint8_t steps[4] = {8, 8, 4, 2};
        uint16_t n = ordinal;
        for (uint8_t pass = 0; pass < 4; ++pass) {
            const uint16_t rows =
                height <= starts[pass]
                    ? 0
                    : uint16_t((height - starts[pass] + steps[pass] - 1) / steps[pass]);
            if (n < rows) {
                out = uint16_t(starts[pass] + n * steps[pass]);
                return true;
            }
            n = uint16_t(n - rows);
        }
        return false;
    }

    struct LzwInput {
        AnimationDecoder *owner;
        uint32_t pos = 0;
        uint8_t blockRemaining = 0;
        uint8_t bits = 0;
        uint32_t bitBuffer = 0;
        bool terminated = false;
        explicit LzwInput(AnimationDecoder *p) : owner(p) {}
        void reset(uint32_t p) {
            pos = p;
            blockRemaining = bits = 0;
            bitBuffer = 0;
            terminated = false;
        }
        bool dataByte(uint8_t &b) {
            if (terminated)
                return false;
            if (!blockRemaining) {
                uint8_t n;
                if (!owner->readByte(pos++, n))
                    return false;
                if (!n) {
                    terminated = true;
                    return false;
                }
                blockRemaining = n;
            }
            if (!owner->readByte(pos++, b))
                return false;
            --blockRemaining;
            owner->serviceSkippedBytes(1);
            return true;
        }
        bool readCode(uint8_t nbits, uint16_t &code) {
            while (bits < nbits) {
                uint8_t b;
                if (!dataByte(b))
                    return false;
                bitBuffer |= uint32_t(b) << bits;
                bits = uint8_t(bits + 8);
            }
            code = uint16_t(bitBuffer & ((1u << nbits) - 1u));
            bitBuffer >>= nbits;
            bits = uint8_t(bits - nbits);
            return true;
        }
        bool finishBlocks() {
            if (terminated)
                return true;
            if (uint64_t(pos) + blockRemaining > owner->fileBytes_)
                return owner->fail(Status::Truncated);
            pos += blockRemaining;
            blockRemaining = 0;
            for (;;) {
                uint8_t n;
                if (!owner->readByte(pos++, n))
                    return false;
                if (!n) {
                    terminated = true;
                    return true;
                }
                if (uint64_t(pos) + n > owner->fileBytes_)
                    return owner->fail(Status::Truncated);
                pos += n;
                owner->serviceSkippedBytes(n);
            }
        }
        uint32_t offsetAfterTerminator() const {
            return pos;
        }
    };

    Read read_ = nullptr;
    void *readContext_ = nullptr;
    uint32_t fileBytes_ = 0, offset_ = 0;
    uint16_t *canvas_ = nullptr;
    size_t canvasPixels_ = 0;
    uint16_t *backup_ = nullptr;
    size_t backupPixels_ = 0;
    Service service_ = nullptr;
    void *serviceContext_ = nullptr;
    uint16_t width_ = 0, height_ = 0, frameCount_ = 0, backgroundIndex_ = 0;
    uint16_t background_ = 0, globalPaletteCount_ = 0;
    uint32_t skippedBytes_ = 0;
    std::array<Color, 256> globalPalette_{};
    // Keep the 16 KiB LZW working set in the decoder object, not on an ESP task stack.
    std::array<uint16_t, 4096> lzwPrefix_{};
    std::array<uint8_t, 4096> lzwSuffix_{};
    std::array<uint8_t, 4096> lzwStack_{};
    Gce gce_{};
    bool finished_ = false, previousValid_ = false, previousClearToTransparent_ = false;
    uint8_t previousDisposal_ = 0;
    uint16_t previousX_ = 0, previousY_ = 0, previousW_ = 0, previousH_ = 0;
    Status status_ = Status::Ready;
};

} // namespace dentaku::gif
