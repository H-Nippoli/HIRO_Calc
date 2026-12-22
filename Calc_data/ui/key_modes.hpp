#pragma once
#include "dentaku_keymap.hpp"
#include "core/greek_letters.hpp"
#include "math_editor.hpp"
#include <algorithm>
#include <string>
#include <string_view>
#include <vector>
#include <stdexcept>

namespace dentaku::keypad {
enum class Mode : unsigned char { Normal, Shift, Alpha, Custom1, Custom2 };
inline constexpr const char *modeNames[] = {"NORMAL", "SHIFT", "ALPHA", "KEY3", "KEY4"};
inline constexpr const char *modeBadges[] = {"N", "S", "A", "K3", "K4"};

// These controls retain their physical meaning in user-defined layers too.
// Built-in SHIFT+AC and expression-only SHIFT/ALPHA+BACK keep their explicit
// existing secondary actions; POWER is outside the TCA matrix entirely.
inline constexpr bool fixedCoreKey(unsigned key) {
    if (key >= 1 && key <= 4)
        return true;
    switch (key) {
    case 5:
    case 6:
    case 8:
    case 9:
    case 10:
    case 12:
    case 41:
    case 42:
    case 56:
    case 57:
    case 65:
        return true;
    default:
        return false;
    }
}

// Static command buffers keep composed ALPHA entry allocation-free.
inline Binding alphaLetterBinding(unsigned index, bool upper = false, bool greek = false) {
    if (index >= 26)
        return {"--", ""};
    struct Tables {
        std::array<std::array<char, 2>, 26> lowerLabels{}, upperLabels{};
        std::array<std::array<char, 8>, 26> lower{}, upper{}, greekLower{}, greekUpper{};
        constexpr Tables() {
            for (unsigned i = 0; i < 26; ++i) {
                lowerLabels[i][0] = char('a' + i);
                upperLabels[i][0] = char('A' + i);
                const char prefix[] = "text ";
                for (unsigned j = 0; j < 5; ++j) {
                    lower[i][j] = upper[i][j] = greekLower[i][j] = greekUpper[i][j] = prefix[j];
                }
                lower[i][5] = char('a' + i);
                upper[i][5] = char('A' + i);
                const auto &letter = dentaku::language::greekAlphabet[i];
                for (unsigned j = 0; letter.lower[j]; ++j)
                    greekLower[i][5 + j] = letter.lower[j];
                for (unsigned j = 0; letter.upper[j]; ++j)
                    greekUpper[i][5 + j] = letter.upper[j];
            }
        }
    };
    static constexpr Tables table{};
    if (greek) {
        const auto &letter = dentaku::language::greekAlphabet[index];
        return {upper ? letter.upper : letter.lower,
                upper ? table.greekUpper[index].data() : table.greekLower[index].data()};
    }
    return {upper ? table.upperLabels[index].data() : table.lowerLabels[index].data(),
            upper ? table.upper[index].data() : table.lower[index].data()};
}

// No matrix of heap strings for built-in layers; only actual SD overrides use RAM.
inline Binding builtinBinding(unsigned key, Mode mode) {
    if (!key || key > physicalEvents.size())
        return {"--", ""};
    if (key <= 4)
        return bindings[key - 1];
    if (mode == Mode::Shift) {
        switch (key) {
        case 7:
            return {"SOLVE", "function solve"};
        case 10:
            return {"SIMPL", "function simplify"};
        case 11:
            return {"EXPAND", "function expand"};
        case 13:
            return {"FACTOR", "function factor"};
        case 14:
            return {"gcd", "function gcd"};
        case 15:
            return {"nroots", "function nroots"};
        case 16:
            return {"x^2", "square"};
        case 17:
            return {"laplace", "function laplace"};
        case 18:
            return {"exp", "function exp"};
        case 19:
            return {"e", "text e"};
        case 20:
            return {"sin^-1", "function asin"};
        case 21:
            return {"cos^-1", "function acos"};
        case 22:
            return {"tan^-1", "function atan"};
        case 23:
            return {"fourier", "function fourier"};
        case 24:
            return {"ifourier", "function ifourier"};
        case 25:
            return {"ilaplace", "function ilaplace"};
        case 26:
            return {"y", "text y"};
        case 27:
            return {"doubleintegrate", "function doubleintegrate"};
        case 28:
            return {"j", "text j"};
        case 29:
            return {"det", "function det"};
        case 30:
            return {"transpose", "function transpose"};
        case 31:
            return {"<", "text <"};
        case 32:
            return {"PARTIAL", "partial"};
        case 33:
            return {"DEFINT", "defintegral"};
        case 34:
            return {"SIGMA", "function sigma"};
        case 35:
            return {"lim", "function limit"};
        case 36:
            return {"nsolve", "function nsolve"};
        case 37:
            return {"variance", "function variance"};
        case 38:
            return {"mean", "function mean"};
        case 39:
            return {"median", "function median"};
        case 40:
            return {"stdev", "function stdev"};
        case 43:
            return {"min", "function min"};
        case 44:
            return {"max", "function max"};
        case 45:
            return {"sum", "function sum"};
        case 46:
            return {"dot", "function dot"};
        case 47:
            return {"samplevariance", "function samplevariance"};
        case 48:
            return {"conj", "function conj"};
        case 49:
            return {"mag", "function mag"};
        case 50:
            return {"arg", "function arg"};
        case 51:
            return {"re", "function re"};
        case 52:
            return {"im", "function im"};
        case 53:
            return {"rect", "function rect"};
        case 54:
            return {"polar", "function polar"};
        case 55:
            return {"approx", "function approx"};
        case 42:
            return {"SHIP", "ship"};
        default:
            break;
        }
    }
    if (mode == Mode::Alpha && key >= 14 && key <= 39)
        return alphaLetterBinding(key - 14);
    if (mode == Mode::Alpha) {
        switch (key) {
        case 7:
            return {"theta", "text θ"};
        case 10:
            return {"phi", "text φ"};
        case 11:
            return {"tau", "text τ"};
        case 13:
            return {"omega", "text ω"};
        case 40:
            return {"POLY DEG", "function degree"};
        case 43:
            return {"sinh", "function sinh"};
        case 44:
            return {"cosh", "function cosh"};
        case 45:
            return {"tanh", "function tanh"};
        case 46:
            return {"fft", "function fft"};
        case 47:
            return {"mod", "function mod"};
        case 48:
            return {"normalpdf", "function normalpdf"};
        case 49:
            return {"normalcdf", "function normalcdf"};
        case 50:
            return {"binompdf", "function binompdf"};
        case 51:
            return {"binomcdf", "function binomcdf"};
        case 52:
            return {"poissonpdf", "function poissonpdf"};
        case 53:
            return {"UPPER NEXT", "alpha upper"};
        case 54:
            return {"GREEK NEXT", "alpha greek"};
        case 55:
            return {"poissoncdf", "function poissoncdf"};
        default:
            break;
        }
    }
    return bindings[key - 1];
}

struct CustomBinding {
    unsigned char key = 0;
    std::string label, command;
};
class PressedKeys {
  public:
    bool accept(unsigned key, bool pressed) {
        if (!key || key > physicalEvents.size())
            return false;
        const auto bit = std::uint64_t(1) << (key - 1);
        if (!pressed) {
            held_ &= ~bit;
            return false;
        }
        if (held_ & bit)
            return false;
        held_ |= bit;
        return true;
    }
    void reset() {
        held_ = 0;
    }

  private:
    std::uint64_t held_ = 0;
};
class KeyModes {
  public:
    static constexpr std::size_t maxFileBytes = 16384, maxLabelBytes = 20, maxCommandBytes = 192;
    static constexpr const char *filePath = "/dentaku/keymap.json";
    Mode mode = Mode::Normal;
    std::string loadStatus = "SD not loaded";
    bool toggle(unsigned key) {
        if (key < 1 || key > 4)
            return false;
        const auto next = static_cast<Mode>(key);
        mode = mode == next ? Mode::Normal : next;
        clearPrefixes();
        return true;
    }
    void reset() {
        mode = Mode::Normal;
        clearPrefixes();
    }
    Binding resolve(unsigned key, Mode view) const {
        if (!key || key > physicalEvents.size())
            return {"--", ""};
        if (key > 4 && view >= Mode::Custom1) {
            if (fixedCoreKey(key))
                return bindings[key - 1];
            const auto &layer = custom_[unsigned(view) - unsigned(Mode::Custom1)];
            const auto entry =
                std::lower_bound(layer.begin(), layer.end(), key,
                                 [](const auto &b, unsigned k) { return b.key < k; });
            if (entry != layer.end() && entry->key == key)
                return {entry->label.c_str(), entry->command.c_str()};
            return {"UNASSIGNED", ""}; // Never silently run a different built-in action.
        }
        return builtinBinding(key, view);
    }
    Binding resolve(unsigned key) const {
        if (mode == Mode::Alpha && key >= 14 && key <= 39)
            return alphaLetterBinding(key - 14, upperNext_, greekNext_);
        return resolve(key, mode);
    }
    bool upperPending() const {
        return upperNext_;
    }
    bool greekPending() const {
        return greekNext_;
    }
    void clearPrefixes() {
        upperNext_ = greekNext_ = false;
    }
    bool togglePrefix(unsigned key) {
        if (mode != Mode::Alpha || (key != 53 && key != 54))
            return false;
        if (key == 53)
            upperNext_ = !upperNext_;
        else
            greekNext_ = !greekNext_;
        return true;
    }
    Binding takeInput(unsigned key, bool expressionInput) {
        const auto result = resolveInput(key, expressionInput);
        // Navigation may reposition the caret; all other real input consumes
        // or cancels pending prefixes. The mode itself stays latched.
        if (key != 6 && key != 8 && key != 9 && key != 12 && key != 53 && key != 54)
            clearPrefixes();
        return result;
    }
    Binding resolveInput(unsigned key, bool expressionInput) const {
        // Built-in BACK remains a way out of menus and variable panels even
        // with a latched modifier. Custom JSON remains explicitly user-owned.
        if (key == 10 && !expressionInput && (mode == Mode::Shift || mode == Mode::Alpha))
            return bindings[key - 1];
        return resolve(key);
    }
    std::size_t count(unsigned layer) const {
        return layer < 2 ? custom_[layer].size() : 0;
    }
    std::size_t payloadBytes() const {
        std::size_t result = 0;
        for (const auto &layer : custom_)
            for (const auto &b : layer)
                result += b.label.size() + b.command.size();
        return result;
    }
    std::size_t allocatedBytes() const {
        // Capacity estimate, excluding allocator bookkeeping and inline SSO bytes.
        std::size_t result = 0;
        for (const auto &layer : custom_) {
            result += layer.capacity() * sizeof(CustomBinding);
            for (const auto &b : layer)
                for (const auto *s : {&b.label, &b.command})
                    if (s->capacity() > std::string().capacity())
                        result += s->capacity() + 1;
        }
        return result;
    }
    // Schema-specific JSON reader: fixed nesting, bounded strings and two layers.
    // Parse into a temporary object, then publish both layers atomically on success.
    void load(std::string_view json) {
        if (json.size() > maxFileBytes)
            throw std::runtime_error("Key JSON exceeds 16 KiB");
        Reader r(json);
        std::array<std::vector<CustomBinding>, 2> candidate;
        bool version = false;
        unsigned seen = 0;
        r.expect('{');
        if (!r.take('}'))
            do {
                auto field = r.string(16);
                r.expect(':');
                if (field == "version") {
                    if (version)
                        r.fail("Duplicate version");
                    version = true;
                    r.expect('1');
                } else if (field == "key3" || field == "key4") {
                    const unsigned index = field == "key3" ? 0 : 1, bit = 1u << index;
                    if (seen & bit)
                        r.fail("Duplicate layer");
                    seen |= bit;
                    std::uint64_t seenKeys = 0;
                    r.expect('{');
                    if (!r.take('}'))
                        do {
                            auto number = r.string(5);
                            if (number.rfind("KEY", 0) != 0 || number.size() < 4 ||
                                number[3] == '0')
                                r.fail("Use KEY5..KEY57");
                            unsigned key = 0;
                            for (std::size_t i = 3; i < number.size(); ++i) {
                                if (number[i] < '0' || number[i] > '9')
                                    r.fail("Invalid key number");
                                key = key * 10 + unsigned(number[i] - '0');
                            }
                            if (key < 5 || key > physicalEvents.size())
                                r.fail("KEY1..4 are fixed mode keys; use KEY5..KEY57");
                            auto &layer = candidate[index];
                            const auto keyBit = std::uint64_t(1) << (key - 1);
                            if (seenKeys & keyBit)
                                r.fail("Duplicate key");
                            seenKeys |= keyBit;
                            r.expect(':');
                            r.expect('{');
                            CustomBinding b;
                            b.key = key;
                            unsigned members = 0;
                            if (!r.take('}'))
                                do {
                                    auto member = r.string(12);
                                    r.expect(':');
                                    const unsigned flag = member == "label"     ? 1
                                                          : member == "command" ? 2
                                                                                : 0;
                                    if (!flag || (members & flag))
                                        r.fail("Use unique label and command");
                                    members |= flag;
                                    if (flag == 1)
                                        b.label = r.string(maxLabelBytes);
                                    else
                                        b.command = r.string(maxCommandBytes);
                                } while (r.commaOrEnd());
                            if (members != 3 || b.label.empty() || !validCommand(b.command))
                                r.fail("Invalid label or calculator command");
                            if (fixedCoreKey(key)) {
                                const auto &fixed = bindings[key - 1];
                                if (b.label != fixed.label || b.command != fixed.command)
                                    r.fail("Fixed core key cannot be reassigned");
                                continue; // Canonical duplicate needs no stored strings.
                            }
                            layer.push_back(std::move(b));
                        } while (r.commaOrEnd());
                } else
                    r.fail("Unknown key JSON field");
            } while (r.commaOrEnd());
        if (!version || !r.done())
            r.fail("Require version 1 and a complete JSON object");
        for (auto &layer : candidate) {
            std::sort(layer.begin(), layer.end(),
                      [](const auto &a, const auto &b) { return a.key < b.key; });
            layer.shrink_to_fit();
        }
        custom_.swap(candidate);
        loadStatus = "SD JSON loaded";
    }
    static bool validCommand(std::string_view s) {
        if (s.empty() || s.size() > maxCommandBytes)
            return false;
        if (s.substr(0, 5) == "text ")
            return s.size() > 5 && s.size() <= 85 && s.find('\\') == s.npos;
        if (s.substr(0, 5) == "eval ")
            return s.size() > 5;
        if (s.substr(0, 4) == "app ") {
            s.remove_prefix(4);
            if (s.empty() || s.size() > 32)
                return false;
            for (char c : s)
                if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-'))
                    return false;
            return true;
        }
        if (s.substr(0, 9) == "function ") {
            s.remove_prefix(9);
            auto space = s.find(' ');
            auto name = s.substr(0, space);
            if (name.empty() || name.size() > 40 ||
                !((name[0] >= 'a' && name[0] <= 'z') || (name[0] >= 'A' && name[0] <= 'Z')))
                return false;
            for (char c : name)
                if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                      c == '_'))
                    return false;
            unsigned count = 0;
            if (space != s.npos) {
                auto slots = s.substr(space + 1);
                if (slots.size() != 1 || slots[0] < '1' || slots[0] > '8')
                    return false;
                count = slots[0] - '0';
            }
            try {
                ui::MathEditor probe;
                return probe.insertFunction(std::string(name), count);
            } catch (const std::exception &) {
                return false;
            }
        }
        constexpr const char *commands[] = {
            "left",        "right",    "up",         "down",     "del",       "clear",
            "calc",        "advanced", "menu",       "exe",      "cancel",    "frac",
            "root",        "power",    "paren",      "diff",     "partial",   "integral",
            "defintegral", "history",  "science",    "settings", "functions", "graph2d",
            "graph3d",     "vars",     "expression", "units",    "graph",     "resultformat toggle",
            "times10",     "square",   "apps",       "run"};
        for (auto command : commands)
            if (s == command)
                return true;
        return false;
    }

  private:
    bool upperNext_ = false, greekNext_ = false;
    std::array<std::vector<CustomBinding>, 2> custom_;
    class Reader {
      public:
        explicit Reader(std::string_view input) : input_(input) {}
        [[noreturn]] void fail(const char *message) const {
            throw std::runtime_error(std::string(message) + " at byte " +
                                     std::to_string(position_));
        }
        bool take(char c) {
            skip();
            if (position_ < input_.size() && input_[position_] == c) {
                ++position_;
                return true;
            }
            return false;
        }
        void expect(char c) {
            if (!take(c))
                fail("Malformed key JSON");
        }
        bool done() {
            skip();
            return position_ == input_.size();
        }
        bool commaOrEnd() {
            if (take('}'))
                return false;
            expect(',');
            return true;
        }
        std::string string(std::size_t maximum) {
            expect('"');
            std::string out;
            while (position_ < input_.size()) {
                unsigned char c = input_[position_++];
                if (c == '"')
                    return out;
                if (c == '\\') {
                    if (position_ == input_.size())
                        fail("Incomplete JSON escape");
                    c = input_[position_++];
                    if (c == 'u') {
                        unsigned value = 0;
                        for (unsigned i = 0; i < 4; ++i) {
                            if (position_ == input_.size())
                                fail("Incomplete unicode escape");
                            const char h = input_[position_++];
                            unsigned digit = h >= '0' && h <= '9'   ? h - '0'
                                             : h >= 'a' && h <= 'f' ? h - 'a' + 10
                                             : h >= 'A' && h <= 'F' ? h - 'A' + 10
                                                                    : 16;
                            if (digit == 16)
                                fail("Invalid unicode escape");
                            value = value * 16 + digit;
                        }
                        if (dentaku::language::isGreekLetter(value)) {
                            if (out.size() + 2 > maximum)
                                fail("Key string too long");
                            out += char(0xc0 | (value >> 6));
                            out += char(0x80 | (value & 0x3f));
                            continue;
                        }
                        if (value < 32 || value > 126)
                            fail("Use printable ASCII or Greek letters");
                        c = value;
                    } else if (c != '"' && c != '\\' && c != '/')
                        fail("Control characters are not supported");
                }
                if (c >= 0x80) {
                    const auto at = position_ - 1;
                    const auto ch = dentaku::language::readUtf8(input_, at);
                    if (!ch.bytes || !dentaku::language::isGreekLetter(ch.codepoint))
                        fail("Use printable ASCII or Greek letters");
                    if (out.size() + ch.bytes > maximum)
                        fail("Key string too long");
                    out.append(input_.substr(at, ch.bytes));
                    position_ = at + ch.bytes;
                    continue;
                }
                if (c < 32 || c > 126)
                    fail("Use printable ASCII or Greek letters");
                if (out.size() == maximum)
                    fail("Key string too long");
                out += char(c);
            }
            fail("Unterminated JSON string");
        }

      private:
        std::string_view input_;
        std::size_t position_ = 0;
        void skip() {
            while (position_ < input_.size() &&
                   (input_[position_] == ' ' || input_[position_] == '\t' ||
                    input_[position_] == '\r' || input_[position_] == '\n'))
                ++position_;
        }
    };
};
} // namespace dentaku::keypad
