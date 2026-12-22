#pragma once

#include <cstddef>

struct EngineLimits {
    std::size_t maxInputLength = 512;
    std::size_t maxTokens = 256;
    std::size_t maxNodes = 1024;
    std::size_t maxTreeDepth = 64;
    std::size_t maxOutputLength = 4096;
};
