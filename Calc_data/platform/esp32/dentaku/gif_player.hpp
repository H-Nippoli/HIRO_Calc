#pragma once

#include "ui/gif_animation.hpp"
#include <cstdint>
#include <memory>
#include <vector>

namespace dentaku::animation {
// Original, generated artwork. Clear codes keep the tiny four-colour encoder
// simple and its LZW code width fixed at three bits.
inline std::vector<std::uint8_t> builtinGif() {
    std::vector<std::uint8_t> bytes{'G', 'I', 'F', '8', '9', 'a', 96, 0,   64,  0,   0x81, 0, 0,
                                    12,  25,  36,  35,  211, 255, 55, 220, 143, 255, 182,  69};
    for (unsigned frame = 0; frame < 4; ++frame) {
        const std::uint8_t control[]{0x21, 0xf9, 4, 4,  15, 0,  0, 0, 0x2c, 0,
                                     0,    0,    0, 96, 0,  64, 0, 0, 2};
        bytes.insert(bytes.end(), std::begin(control), std::end(control));
        std::vector<std::uint8_t> packed;
        std::uint32_t bits = 0;
        unsigned count = 0;
        auto code = [&](unsigned value) {
            bits |= value << count;
            count += 3;
            while (count >= 8) {
                packed.push_back(std::uint8_t(bits));
                bits >>= 8;
                count -= 8;
            }
        };
        for (unsigned y = 0; y < 64; ++y)
            for (unsigned x = 0; x < 96; ++x) {
                unsigned color = 0;
                if (x >= 27 && x < 69 && y >= 5 && y < 59) {
                    color = 1;
                    if (x >= 30 && x < 66 && y >= 8 && y < 56)
                        color = 0;
                    if (x >= 33 && x < 63 && y >= 12 && y < 24)
                        color = 2;
                    if (y >= 30 && y < 52 && x >= 34 && x < 62 && ((x - 34) % 10) < 6 &&
                        ((y - 30) % 9) < 5)
                        color = 1 + (frame + (x - 34) / 10 + (y - 30) / 9) % 3;
                }
                code(4);
                code(color);
            }
        code(5);
        if (count)
            packed.push_back(std::uint8_t(bits));
        for (std::size_t at = 0; at < packed.size();) {
            const auto n = std::min<std::size_t>(255, packed.size() - at);
            bytes.push_back(std::uint8_t(n));
            bytes.insert(bytes.end(), packed.begin() + at, packed.begin() + at + n);
            at += n;
        }
        bytes.push_back(0);
    }
    bytes.push_back(0x3b);
    return bytes;
}

class Player {
  public:
    enum class Tick { Waiting, Frame, Finished, Error };
    bool start(std::vector<std::uint8_t> bytes, unsigned screenWidth, unsigned screenHeight,
               bool repeat, gif::AnimationDecoder::Service service = nullptr,
               void *context = nullptr) {
        stop();
        if (bytes.size() < 13 || bytes.size() > gif::AnimationDecoder::kMaxFileBytes)
            return false;
        const unsigned width = bytes[6] | (unsigned(bytes[7]) << 8),
                       height = bytes[8] | (unsigned(bytes[9]) << 8);
        if (!width || !height || width > screenWidth || height > screenHeight)
            return false;
        source_ = std::move(bytes);
        canvas_.resize(width * height);
        backup_.resize(width * height);
        decoder_ = std::make_unique<gif::AnimationDecoder>(
            read, this, std::uint32_t(source_.size()), canvas_.data(), canvas_.size(),
            backup_.data(), backup_.size(), service, context);
        if (decoder_->begin() != gif::AnimationDecoder::Status::Ready) {
            stop();
            return false;
        }
        repeat_ = repeat;
        active_ = true;
        first_ = true;
        return true;
    }
    Tick tick(std::uint32_t now) {
        if (!active_)
            return Tick::Finished;
        if (first_) {
            first_ = false;
            started_ = now;
            next_ = now;
        }
        if (!repeat_ && now - started_ >= 120000u) {
            active_ = false;
            return Tick::Error;
        }
        if (std::int32_t(now - next_) < 0)
            return Tick::Waiting;
        gif::AnimationDecoder::FrameInfo frame;
        auto status = decoder_->nextFrame(frame);
        if (status == gif::AnimationDecoder::Status::Finished && repeat_) {
            if (decoder_->begin() != gif::AnimationDecoder::Status::Ready) {
                active_ = false;
                return Tick::Error;
            }
            status = decoder_->nextFrame(frame);
        }
        if (status == gif::AnimationDecoder::Status::Frame) {
            delayMs_ = std::uint32_t(frame.delayCs) * 10u;
            next_ = now + delayMs_;
            ++frames_;
            return Tick::Frame;
        }
        active_ = false;
        return status == gif::AnimationDecoder::Status::Finished ? Tick::Finished : Tick::Error;
    }
    void presented(std::uint32_t now) {
        if (active_)
            next_ = now + delayMs_;
    }
    bool active() const {
        return active_;
    }
    unsigned width() const {
        return decoder_ ? decoder_->width() : 0;
    }
    unsigned height() const {
        return decoder_ ? decoder_->height() : 0;
    }
    const std::uint16_t *pixels() const {
        return canvas_.data();
    }
    std::uint32_t frames() const {
        return frames_;
    }
    void stop() {
        active_ = false;
        decoder_.reset();
        std::vector<std::uint8_t>().swap(source_);
        std::vector<std::uint16_t>().swap(canvas_);
        std::vector<std::uint16_t>().swap(backup_);
        frames_ = 0;
    }

  private:
    static bool read(void *context, std::uint32_t offset, std::uint8_t *out, std::size_t size) {
        auto &source = static_cast<Player *>(context)->source_;
        if (offset > source.size() || size > source.size() - offset)
            return false;
        std::copy_n(source.data() + offset, size, out);
        return true;
    }
    std::vector<std::uint8_t> source_;
    std::vector<std::uint16_t> canvas_, backup_;
    std::unique_ptr<gif::AnimationDecoder> decoder_;
    bool active_ = false, repeat_ = false, first_ = true;
    std::uint32_t next_ = 0, started_ = 0, frames_ = 0, delayMs_ = 20;
};
} // namespace dentaku::animation
