#pragma once

#include <cstddef>
#include <cstdint>
#include <limits>

namespace dentaku::storage {

// Arduino File::seek takes uint32_t even when the host's size_t is wider.
// Keep both the starting offset and resulting file size representable.
constexpr bool fileRangeFits(std::size_t offset, std::size_t bytes) {
    constexpr auto maximum = std::numeric_limits<std::uint32_t>::max();
    return offset <= maximum && bytes <= maximum - offset;
}

} // namespace dentaku::storage
