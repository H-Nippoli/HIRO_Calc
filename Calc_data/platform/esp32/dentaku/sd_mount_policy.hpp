#pragma once

namespace dentaku::storage {

struct SdMountProfile {
    unsigned width;
    unsigned clockKHz;
};

struct SdMountResult {
    bool mounted = false;
    SdMountProfile profile{};
    unsigned attempts = 0;
};

// Try the normal four-bit profile first, then the conservative one-bit
// profile. Hardware and filesystem setup remain in the supplied callbacks.
template <class Present, class Mount, class Release>
SdMountResult mountSdWithFallback(unsigned normalClockKHz, Present present, Mount mount,
                                  Release release) {
    const SdMountProfile profiles[]{{4, normalClockKHz}, {1, 400}};
    SdMountResult result{};

    for (const auto profile : profiles) {
        if (!present())
            break;

        ++result.attempts;
        bool didMount = false;
        try {
            didMount = mount(profile);
        } catch (...) {
            try {
                release();
            } catch (...) {
                // Preserve the mount exception; release is best-effort cleanup.
            }
            throw;
        }

        if (didMount) {
            if (present()) {
                result.mounted = true;
                result.profile = profile;
                return result;
            }
            release();
            break;
        }

        release();
    }

    return result;
}

} // namespace dentaku::storage
