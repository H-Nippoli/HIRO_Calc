#pragma once

#include <array>
#include <cstdint>

namespace dentaku::platform {

// Portable policy for an optional, removable SD card. The caller owns all
// hardware and filesystem work; in particular, CardRemoved must invalidate
// handles without attempting a final write to the removed medium.
class SdPresence {
  public:
    enum class Action { None, CardRemoved, MountRequested };

    static constexpr std::uint32_t debounceMs = 60;
    static constexpr unsigned maxMountAttempts = 3;
    static constexpr std::array<std::uint32_t, maxMountAttempts> retryDelayMs{{0, 500, 1500}};

    // cardPresent is the already polarity-normalized detect pin state.
    // mountingAllowed should be false while busy, during USB shared-storage
    // ownership, or while shutdown is in progress.
    Action poll(std::uint32_t nowMs, bool cardPresent, bool mountingAllowed) {
        if (!sampleInitialized_) {
            sampleInitialized_ = true;
            candidatePresent_ = cardPresent;
            candidateSinceMs_ = nowMs;
        } else if (cardPresent != candidatePresent_) {
            candidatePresent_ = cardPresent;
            candidateSinceMs_ = nowMs;
        }

        if (candidatePresent_ != stablePresent_ &&
            elapsed(nowMs, candidateSinceMs_) >= debounceMs) {
            stablePresent_ = candidatePresent_;
            if (!stablePresent_) {
                attempts_ = 0;
                mounted_ = false;
                retryAtMs_ = nowMs;
                if (wasMounted_) {
                    wasMounted_ = false;
                    return Action::CardRemoved;
                }
            } else {
                attempts_ = 0;
                retryAtMs_ = nowMs;
            }
        }

        if (!stablePresent_ || !mountingAllowed || mounted_ || attempts_ >= maxMountAttempts)
            return Action::None;
        if (attempts_ && elapsed(nowMs, retryAtMs_) < retryDelayMs[attempts_])
            return Action::None;
        ++attempts_;
        return Action::MountRequested;
    }

    // Call once for each MountRequested result. Success tracks the mounted
    // lifetime; failure schedules a bounded retry from the completion time.
    void mountFinished(std::uint32_t nowMs, bool success) {
        if (success) {
            // A mount may have happened at boot or through an explicit UI
            // action before the polling state machine observed insertion.
            // Adopt it as the current physical-card baseline so a later
            // debounced removal still emits CardRemoved.
            sampleInitialized_ = true;
            candidatePresent_ = true;
            stablePresent_ = true;
            mounted_ = true;
            wasMounted_ = true;
            attempts_ = 0;
            retryAtMs_ = nowMs;
        } else {
            mounted_ = false;
            // Explicit/manual mount attempts also consume the bounded retry
            // budget. A poll-requested mount has already incremented it.
            if (attempts_ == 0)
                attempts_ = 1;
            sampleInitialized_ = true;
            candidatePresent_ = true;
            stablePresent_ = true;
            retryAtMs_ = nowMs;
        }
    }

    bool present() const {
        return stablePresent_;
    }
    bool mounted() const {
        return mounted_;
    }
    unsigned attempts() const {
        return attempts_;
    }

  private:
    static std::uint32_t elapsed(std::uint32_t now, std::uint32_t then) {
        return now - then; // unsigned arithmetic handles millis() wraparound
    }

    bool sampleInitialized_ = false;
    bool candidatePresent_ = false;
    bool stablePresent_ = false;
    bool mounted_ = false;
    bool wasMounted_ = false;
    std::uint32_t candidateSinceMs_ = 0;
    std::uint32_t retryAtMs_ = 0;
    unsigned attempts_ = 0;
};

} // namespace dentaku::platform
