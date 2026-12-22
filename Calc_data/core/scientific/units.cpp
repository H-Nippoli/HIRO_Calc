#include "units.hpp"
#include "units_catalog.hpp"
#include "../number/modulo.hpp"
#include "../greek_letters.hpp"
#include "../identifier_names.hpp"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <limits>
#include <sstream>
#include <stdexcept>

namespace dentaku::units {
namespace {
using Dim = Dimension;
constexpr int maxDimension = 64;
constexpr int maxUnitExponent = 32;
constexpr unsigned maxDepth = 128;
constexpr std::size_t maxNodes = 4096;
constexpr double pi = 3.141592653589793238462643383279502884;

bool zero(const Dim &d) {
    return d == Dim{};
}

std::complex<double> checked(std::complex<double> v) {
    if (!std::isfinite(v.real()) || !std::isfinite(v.imag()))
        throw std::overflow_error("Unit evaluation produced a non-finite value");
    return v;
}

void checkDimension(const Dim &d) {
    for (int power : d)
        if (power < -maxDimension || power > maxDimension)
            throw std::overflow_error("Unit dimension is out of range");
}

Quantity number(std::complex<double> value) {
    return {checked(value), {}};
}

bool lookupUnit(const std::string &name, Quantity &out, const Catalog *catalog) {
    static const Catalog builtinCatalog;
    const Catalog &units = catalog ? *catalog : builtinCatalog;
    for (std::size_t i = 0; i < units.size(); ++i) {
        const auto &unit = units.entry(i);
        if (name == unit.symbol) {
            out = {{unit.scale, 0.0}, unit.dimension};
            return true;
        }
    }
    struct Prefix {
        char symbol;
        double scale;
    };
    constexpr Prefix prefixes[] = {{'p', 1e-12}, {'n', 1e-9}, {'u', 1e-6}, {'m', 1e-3},
                                   {'k', 1e3},   {'M', 1e6},  {'G', 1e9}};
    for (const auto &prefix : prefixes) {
        if (name.size() < 2 || name[0] != prefix.symbol)
            continue;
        const std::string base = name.substr(1);
        for (std::size_t i = 0; i < units.size(); ++i) {
            const auto &unit = units.entry(i);
            if (!unit.prefixable || base != unit.symbol)
                continue;
            out = {{prefix.scale * unit.scale, 0.0}, unit.dimension};
            return true;
        }
    }
    return false;
}

Quantity eval(const AstNode &node, unsigned depth, std::size_t &visited, const Catalog *catalog) {
    if (depth > maxDepth || ++visited > maxNodes)
        throw std::length_error("Unit expression limit exceeded");
    switch (node.type) {
    case NodeType::Number: {
        const double v = node.numberValue.toDouble();
        if (!std::isfinite(v))
            throw std::overflow_error("Non-finite numeric literal");
        return number({v, 0.0});
    }
    case NodeType::Variable: {
        if (node.text == "pi")
            return number({pi, 0.0});
        if (node.text == "e")
            return number({std::exp(1.0), 0.0});
        if (node.text == "i" || node.text == "j")
            return number({0.0, 1.0});
        Quantity result;
        if (lookupUnit(node.text, result, catalog))
            return result;
        throw std::invalid_argument("Unknown unit or constant: " + node.text);
    }
    case NodeType::UnaryOperation: {
        if (!node.left)
            throw std::invalid_argument("Missing unary operand");
        Quantity a = eval(*node.left, depth + 1, visited, catalog);
        if (node.text == "+")
            return a;
        if (node.text == "-") {
            a.value = checked(-a.value);
            return a;
        }
        throw std::invalid_argument("Unsupported unary operator: " + node.text);
    }
    case NodeType::BinaryOperation: {
        if (!node.left || !node.right)
            throw std::invalid_argument("Missing binary operand");
        Quantity a = eval(*node.left, depth + 1, visited, catalog);
        Quantity b = eval(*node.right, depth + 1, visited, catalog);
        Quantity out;
        if (node.text == "+" || node.text == "-") {
            if (a.dimension != b.dimension)
                throw std::invalid_argument("Addition requires matching dimensions");
            out = a;
            out.value = checked(node.text == "+" ? a.value + b.value : a.value - b.value);
            return out;
        }
        if (node.text == "*" || node.text == "/") {
            out.value = node.text == "*" ? checked(a.value * b.value)
                                         : (b.value == std::complex<double>{}
                                                ? throw std::domain_error("Division by zero")
                                                : checked(a.value / b.value));
            for (std::size_t i = 0; i < out.dimension.size(); ++i)
                out.dimension[i] =
                    a.dimension[i] + (node.text == "*" ? b.dimension[i] : -b.dimension[i]);
            checkDimension(out.dimension);
            return out;
        }
        if (node.text == "^") {
            if (!zero(b.dimension))
                throw std::invalid_argument("Exponent must be dimensionless");
            if (b.value.imag() == 0.0 && std::floor(b.value.real()) == b.value.real()) {
                if (std::abs(b.value.real()) > (zero(a.dimension) ? 256 : maxUnitExponent))
                    throw std::overflow_error("Power exponent is out of range");
                const int exponent = static_cast<int>(b.value.real());
                if (!zero(a.dimension)) {
                    for (std::size_t i = 0; i < out.dimension.size(); ++i)
                        out.dimension[i] = a.dimension[i] * exponent;
                    checkDimension(out.dimension);
                }
                if (a.value == std::complex<double>{} && exponent < 0)
                    throw std::domain_error("Zero cannot have a negative power");
                // Some standard libraries implement complex integer powers via
                // logarithms, introducing an imaginary tail for (-2)^2.
                auto factor = exponent < 0 ? checked(1.0 / a.value) : a.value;
                std::complex<double> value{1, 0};
                unsigned remaining = unsigned(std::abs(exponent));
                while (remaining) {
                    if (remaining & 1)
                        value = checked(value * factor);
                    remaining >>= 1;
                    if (remaining)
                        factor = checked(factor * factor);
                }
                out.value = value;
                return out;
            }
            if (!zero(a.dimension))
                throw std::invalid_argument("A dimensional quantity requires an integer exponent");
            if (std::abs(b.value) > 256.0)
                throw std::overflow_error("Power exponent is out of range");
            out.value = checked(std::pow(a.value, b.value));
            return out;
        }
        throw std::invalid_argument("Unsupported binary operator: " + node.text);
    }
    case NodeType::FunctionCall: {
        if (node.text == "mod") {
            if (node.arguments.size() != 2 || !node.arguments[0] || !node.arguments[1])
                throw std::invalid_argument("mod requires exactly two unit arguments");
            auto a = eval(*node.arguments[0], depth + 1, visited, catalog);
            const auto b = eval(*node.arguments[1], depth + 1, visited, catalog);
            if (a.dimension != b.dimension || a.value.imag() != 0 || b.value.imag() != 0)
                throw std::invalid_argument("mod requires real quantities with matching units");
            a.value = {dentaku::number::realModulo(a.value.real(), b.value.real()), 0};
            return a;
        }
        if (node.arguments.size() != 1 || !node.arguments[0])
            throw std::invalid_argument("Unit functions require one argument");
        Quantity a = eval(*node.arguments[0], depth + 1, visited, catalog);
        const auto &name = node.text;
        if (name == "abs" || name == "re" || name == "im" || name == "conj") {
            if (name == "abs")
                a.value = {std::abs(a.value), 0.0};
            else if (name == "re")
                a.value = {a.value.real(), 0.0};
            else if (name == "im")
                a.value = {a.value.imag(), 0.0};
            else
                a.value = std::conj(a.value);
            a.value = checked(a.value);
            return a;
        }
        if (name == "sqrt") {
            for (int power : a.dimension)
                if (power % 2 != 0)
                    throw std::invalid_argument("sqrt requires even unit exponents");
            for (int &power : a.dimension)
                power /= 2;
            a.value = checked(std::sqrt(a.value));
            return a;
        }
        if (name == "arg")
            return number({std::arg(a.value), 0.0});
        if (!zero(a.dimension))
            throw std::invalid_argument(name + " requires a dimensionless argument");
        if (name == "sin")
            a.value = std::sin(a.value);
        else if (name == "cos")
            a.value = std::cos(a.value);
        else if (name == "tan")
            a.value = std::tan(a.value);
        else if (name == "asin")
            a.value = std::asin(a.value);
        else if (name == "acos")
            a.value = std::acos(a.value);
        else if (name == "atan")
            a.value = std::atan(a.value);
        else if (name == "sinh")
            a.value = std::sinh(a.value);
        else if (name == "cosh")
            a.value = std::cosh(a.value);
        else if (name == "tanh")
            a.value = std::tanh(a.value);
        else if (name == "exp")
            a.value = std::exp(a.value);
        else if (name == "ln")
            a.value = std::log(a.value);
        else if (name == "log")
            a.value = std::log(a.value) / std::log(10.0);
        else
            throw std::invalid_argument("Unsupported unit function: " + name);
        a.value = checked(a.value);
        return a;
    }
    }
    throw std::invalid_argument("Unsupported AST node in unit expression");
}

std::string realText(double value, int digits = 12) {
    if (value == 0.0)
        value = 0.0;
    std::ostringstream out;
    out << std::setprecision(digits) << std::defaultfloat << value;
    return out.str();
}

std::string unitText(const Dim &d, bool history = false) {
    struct Named {
        Dim dimension;
        const char *name;
    };
    constexpr Named derived[] = {
        {{1, 2, -3, -2, 0, 0, 0, 0}, "ohm"}, {{0, 0, 0, 1, 0, 0, 0, 0}, "A"},
        {{1, 2, -3, -1, 0, 0, 0, 0}, "V"},   {{1, 2, -3, 0, 0, 0, 0, 0}, "W"},
        {{1, 2, -2, 0, 0, 0, 0, 0}, "J"},    {{1, 2, -2, -2, 0, 0, 0, 0}, "H"},
        {{-1, -2, 4, 2, 0, 0, 0, 0}, "F"},   {{0, 0, -1, 0, 0, 0, 0, 0}, "Hz"},
        {{1, 1, -2, 0, 0, 0, 0, 0}, "N"},    {{1, -1, -2, 0, 0, 0, 0, 0}, "Pa"},
        {{0, 0, 1, 1, 0, 0, 0, 0}, "C"},     {{-1, -2, 3, 2, 0, 0, 0, 0}, "S"},
        {{1, 0, -2, -1, 0, 0, 0, 0}, "T"},   {{1, 2, -2, -1, 0, 0, 0, 0}, "Wb"}};
    for (const auto &unit : derived)
        if (d == unit.dimension)
            return unit.name;
    constexpr const char *base[] = {"kg", "m", "s", "A", "K", "mol", "cd", "JPY"};
    std::string numerator, denominator;
    for (std::size_t i = 0; i < d.size(); ++i) {
        const int power = d[i];
        if (!power)
            continue;
        auto &part = power > 0 ? numerator : denominator;
        if (!part.empty())
            part += '*';
        int remaining = std::abs(power);
        do {
            const int magnitude = history ? std::min(remaining, maxUnitExponent) : remaining;
            part += base[i];
            if (magnitude != 1)
                part += '^' + std::to_string(magnitude);
            remaining -= magnitude;
            if (remaining)
                part += '*';
        } while (remaining);
    }
    if (numerator.empty())
        numerator = "1";
    return denominator.empty() ? numerator : numerator + "/(" + denominator + ")";
}
} // namespace

Quantity evaluate(const AstNode &node, const Catalog *catalog) {
    std::size_t visited = 0;
    return eval(node, 0, visited, catalog);
}

std::string format(const Quantity &quantity, bool engineeringImaginary) {
    checked(quantity.value);
    checkDimension(quantity.dimension);
    const char *imag = engineeringImaginary ? "j" : "i";
    std::string result;
    const double re = quantity.value.real(), im = quantity.value.imag();
    if (im == 0.0)
        result = realText(re);
    else if (re == 0.0)
        result = realText(im) + imag;
    else
        result = realText(re) + (im < 0.0 ? " - " : " + ") + realText(std::abs(im)) + imag;
    if (!zero(quantity.dimension)) {
        if (re != 0.0 && im != 0.0)
            result = "(" + result + ")";
        result += " " + unitText(quantity.dimension);
    }
    return result;
}

std::string source(const Quantity &q) {
    checked(q.value);
    checkDimension(q.dimension);
    auto result = realText(q.value.real(), 17);
    if (q.value.imag() != 0.0)
        result = "(" + result + "+(" + realText(q.value.imag(), 17) + ")*i)";
    if (!zero(q.dimension))
        result += "*(" + unitText(q.dimension, true) + ")";
    return result;
}
std::string normalizeInput(const std::string &input, const std::vector<std::string> &memoryNames) {
    std::string out;
    for (std::size_t i = 0; i < input.size();) {
        // Preserve an entire registered name before interpreting Greek unit
        // aliases. An unregistered kΩ or μA still means kilo-ohm or microamp.
        auto end = i;
        while (end < input.size()) {
            const auto ch = language::readUtf8(input, end);
            if (!ch.bytes || !(language::isGreekLetter(ch.codepoint) || ch.codepoint == '_' ||
                               (ch.codepoint >= 'a' && ch.codepoint <= 'z') ||
                               (ch.codepoint >= 'A' && ch.codepoint <= 'Z') ||
                               (end > i && ch.codepoint >= '0' && ch.codepoint <= '9')))
                break;
            end += ch.bytes;
        }
        if (end > i && language::isMemoryName(input.substr(i, end - i), memoryNames)) {
            out.append(input, i, end - i);
            i = end;
            continue;
        }
        // Normalize the complete unregistered token in one pass, avoiding
        // rescanning suffixes that happen to match a registered memory.
        if (end == i)
            end = language::nextUtf8Offset(input, i);
        while (i < end) {
            const auto byte = static_cast<unsigned char>(input[i]);
            if (i + 1 < input.size() && byte == 0xCE &&
                static_cast<unsigned char>(input[i + 1]) == 0xA9) {
                out += "ohm";
                i += 2;
                continue; // Greek capital omega.
            }
            if (i + 1 < input.size() && byte == 0xCE &&
                static_cast<unsigned char>(input[i + 1]) == 0xBC) {
                out += 'u';
                i += 2;
                continue; // Greek small mu.
            }
            if (i + 1 < input.size() && byte == 0xC2 &&
                static_cast<unsigned char>(input[i + 1]) == 0xB5) {
                out += 'u';
                i += 2;
                continue; // Micro sign.
            }
            out += input[i++];
        }
    }
    return out;
}

} // namespace dentaku::units
