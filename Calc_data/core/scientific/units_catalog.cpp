#include "units_catalog.hpp"
#include "../command/command_catalog.hpp"

#include <cmath>
#include <cstdlib>
#include <stdexcept>
#include <utility>

namespace dentaku::units {
namespace {
constexpr Dimension d(int kg = 0, int m = 0, int s = 0, int a = 0, int k = 0, int mol = 0,
                      int cd = 0, int jpy = 0) {
    return {{kg, m, s, a, k, mol, cd, jpy}};
}
constexpr UnitDefinition builtins[] = {
    {"kg", "kilogram", Category::Engineering, 1.0, d(1), false},
    {"g", "gram", Category::Engineering, 1e-3, d(1), true},
    {"m", "meter", Category::Engineering, 1.0, d(0, 1), true},
    {"s", "second", Category::Engineering, 1.0, d(0, 0, 1), true},
    {"min", "minute", Category::Engineering, 60.0, d(0, 0, 1), false},
    {"h", "hour", Category::Engineering, 3600.0, d(0, 0, 1), false},
    {"day", "day", Category::Engineering, 86400.0, d(0, 0, 1), false},
    {"A", "ampere", Category::Electrical, 1.0, d(0, 0, 0, 1), true},
    {"V", "volt", Category::Electrical, 1.0, d(1, 2, -3, -1), true},
    {"W", "watt", Category::Electrical, 1.0, d(1, 2, -3), true},
    {"J", "joule", Category::Engineering, 1.0, d(1, 2, -2), true},
    {"H", "henry", Category::Electrical, 1.0, d(1, 2, -2, -2), true},
    {"F", "farad", Category::Electrical, 1.0, d(-1, -2, 4, 2), true},
    {"Hz", "hertz", Category::Engineering, 1.0, d(0, 0, -1), true},
    {"ohm", "ohm", Category::Electrical, 1.0, d(1, 2, -3, -2), true},
    {"Ohm", "ohm", Category::Electrical, 1.0, d(1, 2, -3, -2), true},
    {"N", "newton", Category::Engineering, 1.0, d(1, 1, -2), true},
    {"Pa", "pascal", Category::Engineering, 1.0, d(1, -1, -2), true},
    {"L", "liter", Category::Chemistry, 1e-3, d(0, 3), true},
    {"K", "kelvin", Category::Chemistry, 1.0, d(0, 0, 0, 0, 1), true},
    {"mol", "mole", Category::Chemistry, 1.0, d(0, 0, 0, 0, 0, 1), true},
    {"cd", "candela", Category::Engineering, 1.0, d(0, 0, 0, 0, 0, 0, 1), true},
    {"C", "coulomb", Category::Electrical, 1.0, d(0, 0, 1, 1), true},
    {"S", "siemens", Category::Electrical, 1.0, d(-1, -2, 3, 2), true},
    {"T", "tesla", Category::Electrical, 1.0, d(1, 0, -2, -1), true},
    {"Wb", "weber", Category::Electrical, 1.0, d(1, 2, -2, -1), true},
    {"rad", "radian", Category::Engineering, 1.0, d(), false},
    {"JPY", "yen", Category::Economics, 1.0, d(0, 0, 0, 0, 0, 0, 0, 1), false},
    {"pct", "percent", Category::Economics, 0.01, d(), false}};
constexpr const char *prefixes[] = {"p", "n", "u", "m", "k", "M", "G"};
constexpr const char *reserved[] = {"pi",   "e",    "i",    "j",   "complex", "nCr",  "nCn",
                                    "nPr",  "nPn",  "abs",  "re",  "im",      "conj", "sqrt",
                                    "arg",  "sin",  "cos",  "tan", "asin",    "acos", "atan",
                                    "sinh", "cosh", "tanh", "exp", "ln",      "log"};

struct ParsedUnit {
    std::string symbol, label, category;
    double scale = 0;
    Dimension dimension{};
};
class UnitsJsonReader {
  public:
    explicit UnitsJsonReader(const std::string &s) : s_(s) {}
    template <class OnUnit> void parse(double &version, OnUnit onUnit) {
        expect('{');
        unsigned seen = 0;
        if (!take('}')) {
            do {
                auto key = string(16);
                expect(':');
                if (key == "version") {
                    if (seen & 1)
                        fail();
                    seen |= 1;
                    version = number();
                } else if (key == "units") {
                    if (seen & 2)
                        fail();
                    seen |= 2;
                    parseUnits(onUnit);
                } else
                    fail();
            } while (take(','));
            expect('}');
        }
        ws();
        if (pos_ != s_.size() || seen != 3)
            fail();
    }

  private:
    const std::string &s_;
    std::size_t pos_ = 0;
    [[noreturn]] void fail() const {
        throw std::invalid_argument("Invalid units JSON");
    }
    void ws() {
        while (pos_ < s_.size() &&
               (s_[pos_] == ' ' || s_[pos_] == '\t' || s_[pos_] == '\r' || s_[pos_] == '\n'))
            ++pos_;
    }
    bool take(char c) {
        ws();
        if (pos_ < s_.size() && s_[pos_] == c) {
            ++pos_;
            return true;
        }
        return false;
    }
    void expect(char c) {
        if (!take(c))
            fail();
    }
    std::string string(std::size_t limit) {
        ws();
        if (pos_ >= s_.size() || s_[pos_++] != '"')
            fail();
        std::string out;
        while (pos_ < s_.size()) {
            unsigned char c = s_[pos_++];
            if (c == '"')
                return out;
            if (c < 0x20 || c >= 0x80)
                fail();
            if (c == '\\') {
                if (pos_ >= s_.size())
                    fail();
                char e = s_[pos_++];
                if (e == '"' || e == '\\' || e == '/')
                    c = static_cast<unsigned char>(e);
                else
                    fail();
            }
            if (out.size() >= limit)
                fail();
            out += char(c);
        }
        fail();
    }
    double number() {
        ws();
        const auto start = pos_;
        if (pos_ < s_.size() && s_[pos_] == '-')
            ++pos_;
        if (pos_ >= s_.size() || s_[pos_] < '0' || s_[pos_] > '9')
            fail();
        if (s_[pos_] == '0')
            ++pos_;
        else
            while (pos_ < s_.size() && s_[pos_] >= '0' && s_[pos_] <= '9')
                ++pos_;
        if (pos_ < s_.size() && s_[pos_] == '.') {
            ++pos_;
            auto begin = pos_;
            while (pos_ < s_.size() && s_[pos_] >= '0' && s_[pos_] <= '9')
                ++pos_;
            if (begin == pos_)
                fail();
        }
        if (pos_ < s_.size() && (s_[pos_] == 'e' || s_[pos_] == 'E')) {
            ++pos_;
            if (pos_ < s_.size() && (s_[pos_] == '+' || s_[pos_] == '-'))
                ++pos_;
            auto begin = pos_;
            while (pos_ < s_.size() && s_[pos_] >= '0' && s_[pos_] <= '9')
                ++pos_;
            if (begin == pos_)
                fail();
        }
        const auto text = s_.substr(start, pos_ - start);
        char *end = nullptr;
        double v = std::strtod(text.c_str(), &end);
        if (!end || *end || !std::isfinite(v))
            fail();
        return v;
    }
    Dimension dimension() {
        Dimension d{};
        expect('[');
        for (std::size_t i = 0; i < 8; ++i) {
            if (i)
                expect(',');
            const double v = number();
            if (std::floor(v) != v || v < -32 || v > 32)
                fail();
            d[i] = static_cast<int>(v);
        }
        expect(']');
        return d;
    }
    template <class OnUnit> void parseUnits(OnUnit onUnit) {
        expect('[');
        if (take(']'))
            return;
        std::size_t count = 0;
        do {
            if (++count > 64)
                throw std::invalid_argument("Too many custom units");
            ParsedUnit u;
            unsigned seen = 0;
            expect('{');
            if (take('}'))
                fail();
            do {
                const auto key = string(16);
                expect(':');
                unsigned bit = 0;
                if (key == "symbol")
                    bit = 1;
                else if (key == "label")
                    bit = 2;
                else if (key == "category")
                    bit = 4;
                else if (key == "scale")
                    bit = 8;
                else if (key == "dimension")
                    bit = 16;
                else
                    fail();
                if (seen & bit)
                    fail();
                seen |= bit;
                if (bit == 1)
                    u.symbol = string(16);
                else if (bit == 2)
                    u.label = string(32);
                else if (bit == 4)
                    u.category = string(16);
                else if (bit == 8)
                    u.scale = number();
                else
                    u.dimension = dimension();
            } while (take(','));
            expect('}');
            if (seen != 31)
                fail();
            onUnit(std::move(u));
        } while (take(','));
        expect(']');
    }
};

bool asciiLetters(const std::string &s) {
    if (s.empty())
        return false;
    for (unsigned char c : s)
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')))
            return false;
    return true;
}
Category category(const std::string &s) {
    if (s == "Electrical")
        return Category::Electrical;
    if (s == "Engineering")
        return Category::Engineering;
    if (s == "Chemistry")
        return Category::Chemistry;
    if (s == "Economics")
        return Category::Economics;
    throw std::invalid_argument("Invalid unit category");
}
}

Catalog::Catalog() = default;
std::size_t Catalog::size() const noexcept {
    return sizeof(builtins) / sizeof(builtins[0]) + custom_.size();
}
UnitDefinition Catalog::entry(std::size_t index) const {
    if (index < sizeof(builtins) / sizeof(builtins[0]))
        return builtins[index];
    const auto &u = custom_.at(index - sizeof(builtins) / sizeof(builtins[0]));
    return {u.symbol.c_str(), u.label.c_str(), u.category, u.scale, u.dimension, false};
}
const char *categoryName(Category c) noexcept {
    switch (c) {
    case Category::Electrical:
        return "Electrical";
    case Category::Engineering:
        return "Engineering";
    case Category::Chemistry:
        return "Chemistry";
    case Category::Economics:
        return "Economics";
    }
    return "Engineering";
}

void Catalog::loadJson(const std::string &json) {
    if (json.size() > 32768)
        throw std::length_error("Units JSON exceeds 32 KiB");
    std::vector<OwnedDefinition> next;
    double version = 0;
    UnitsJsonReader(json).parse(version, [&](ParsedUnit u) {
        if (!asciiLetters(u.symbol) || u.symbol.size() > 16 || u.label.empty() ||
            u.label.size() > 32)
            throw std::invalid_argument("Invalid unit symbol or label");
        for (unsigned char c : u.label)
            if (c < 0x20 || c >= 0x80)
                throw std::invalid_argument("Unit labels must be printable ASCII");
        if (!(u.scale > 0) || !std::isfinite(u.scale))
            throw std::invalid_argument("Invalid unit scale");
        const auto catValue = category(u.category);
        for (const auto *name : reserved)
            if (u.symbol == name)
                throw std::invalid_argument("Reserved unit symbol");
        for (const auto &command : commandCatalog())
            if (u.symbol == command.name)
                throw std::invalid_argument("Unit symbol conflicts with calculator function");
        for (const auto &b : builtins) {
            if (u.symbol == b.symbol)
                throw std::invalid_argument("Unit symbol conflicts with builtin");
            for (const auto *p : prefixes)
                if (b.prefixable && u.symbol == std::string(p) + b.symbol)
                    throw std::invalid_argument("Unit symbol conflicts with prefixed builtin");
        }
        for (const auto &old : next) {
            if (u.symbol == old.symbol)
                throw std::invalid_argument("Duplicate unit symbol");
            for (const auto *p : prefixes)
                if (u.symbol == std::string(p) + old.symbol)
                    throw std::invalid_argument("Unit symbol conflicts with prefix");
        }
        next.push_back({std::move(u.symbol), std::move(u.label), catValue, u.scale, u.dimension});
    });
    if (version != 1)
        throw std::invalid_argument("Unsupported units JSON version");
    custom_.swap(next);
}

} // namespace dentaku::units
