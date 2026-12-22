#pragma once

#include "command/command_catalog.hpp"
#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

namespace dentaku::language {
// The lexer and display share the same case-sensitive vocabulary. String views
// refer to static literals/catalog entries, so the index owns no copies of names.
inline const std::vector<std::string_view> &functionNames() {
    static const auto names = [] {
        std::vector<std::string_view> result = {
            "array", "complex", "set", "giac", "sin", "cos", "tan",  "asin", "acos", "atan",
            "sqrt",  "exp",     "ln",  "log",  "abs", "erf", "erfc", "sinh", "cosh", "tanh"};
        result.reserve(result.size() + commandCatalog().size());
        for (const auto &command : commandCatalog())
            result.push_back(command.name);
        std::sort(result.begin(), result.end());
        result.erase(std::unique(result.begin(), result.end()), result.end());
        return result;
    }();
    return names;
}

inline bool isFunctionName(std::string_view name) {
    if (name.size() < 2)
        return false;
    const auto &names = functionNames();
    return std::binary_search(names.begin(), names.end(), name);
}

inline bool isReservedIdentifier(std::string_view name) {
    if (isFunctionName(name))
        return true;
    for (const auto *value : {"i", "j", "e", "pi", "inf", "theta", "real", "positive",
                              "nonnegative", "nonzero", "integer"})
        if (name == value)
            return true;
    return false;
}

inline bool isMemoryName(std::string_view name, const std::vector<std::string> &names) {
    return std::any_of(names.begin(), names.end(),
                       [&](const auto &candidate) { return candidate == name; });
}
} // namespace dentaku::language
