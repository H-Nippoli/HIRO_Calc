#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace dentaku::language {

struct GreekLetter {
    char latin;
    const char *lower;
    const char *upper;
};

// Phonetic mathematical mapping; j/v provide variant theta/final sigma.
inline constexpr std::array<GreekLetter, 26> greekAlphabet{{
    {'a', "α", "Α"}, {'b', "β", "Β"}, {'c', "χ", "Χ"}, {'d', "δ", "Δ"}, {'e', "ε", "Ε"},
    {'f', "φ", "Φ"}, {'g', "γ", "Γ"}, {'h', "η", "Η"}, {'i', "ι", "Ι"}, {'j', "ϑ", "Θ"},
    {'k', "κ", "Κ"}, {'l', "λ", "Λ"}, {'m', "μ", "Μ"}, {'n', "ν", "Ν"}, {'o', "ο", "Ο"},
    {'p', "π", "Π"}, {'q', "θ", "Θ"}, {'r', "ρ", "Ρ"}, {'s', "σ", "Σ"}, {'t', "τ", "Τ"},
    {'u', "υ", "Υ"}, {'v', "ς", "Σ"}, {'w', "ω", "Ω"}, {'x', "ξ", "Ξ"}, {'y', "ψ", "Ψ"},
    {'z', "ζ", "Ζ"},
}};

inline const GreekLetter *greekLetterForLatin(char letter) noexcept {
    return letter >= 'a' && letter <= 'z' ? &greekAlphabet[std::size_t(letter - 'a')] : nullptr;
}

struct Utf8Character {
    char32_t codepoint = 0;
    std::size_t bytes = 0;
};

// Invalid/truncated UTF-8 has bytes==0; callers can reject it or advance one byte.
inline Utf8Character readUtf8(std::string_view text, std::size_t offset) noexcept {
    if (offset >= text.size())
        return {};
    const auto first = static_cast<unsigned char>(text[offset]);
    if (first < 0x80)
        return {first, 1};
    const std::size_t bytes = first >= 0xc2 && first <= 0xdf   ? 2
                              : first >= 0xe0 && first <= 0xef ? 3
                              : first >= 0xf0 && first <= 0xf4 ? 4
                                                               : 0;
    if (!bytes || bytes > text.size() - offset)
        return {};
    char32_t point = first & (bytes == 2 ? 0x1f : bytes == 3 ? 0x0f : 0x07);
    for (std::size_t i = 1; i < bytes; ++i) {
        const auto byte = static_cast<unsigned char>(text[offset + i]);
        if ((byte & 0xc0) != 0x80)
            return {};
        point = (point << 6) | (byte & 0x3f);
    }
    if ((bytes == 2 && point < 0x80) || (bytes == 3 && point < 0x800) ||
        (bytes == 4 && point < 0x10000) || point > 0x10ffff || (point >= 0xd800 && point <= 0xdfff))
        return {};
    return {point, bytes};
}

inline bool isGreekLetter(char32_t point) noexcept {
    return (point >= U'Α' && point <= U'Ω' && point != 0x03a2) ||
           (point >= U'α' && point <= U'ω') || point == U'ϑ';
}

inline bool containsGreek(std::string_view text) noexcept {
    for (std::size_t i = 0; i < text.size();) {
        const auto ch = readUtf8(text, i);
        if (ch.bytes && isGreekLetter(ch.codepoint))
            return true;
        i += ch.bytes ? ch.bytes : 1;
    }
    return false;
}

inline std::size_t nextUtf8Offset(std::string_view text, std::size_t offset) noexcept {
    if (offset >= text.size())
        return text.size();
    const auto ch = readUtf8(text, offset);
    return offset + (ch.bytes ? ch.bytes : 1);
}

inline std::size_t previousUtf8Offset(std::string_view text, std::size_t offset) noexcept {
    offset = offset > text.size() ? text.size() : offset;
    if (!offset)
        return 0;
    auto previous = offset - 1;
    while (previous && (static_cast<unsigned char>(text[previous]) & 0xc0) == 0x80)
        --previous;
    return previous;
}

// Keep existing theta-variable and pi-constant semantics and saved expressions.
// Other Greek letters, including capitals and compound identifiers, stay UTF-8.
inline std::string canonicalGreekIdentifier(std::string_view name) {
    if (name == "θ")
        return "theta";
    if (name == "π")
        return "pi";
    return std::string(name);
}

} // namespace dentaku::language
