#include "complex_evaluator.hpp"
#include "number/modulo.hpp"

#include <cmath>
#include <complex>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <vector>

namespace {
constexpr double PI = 3.14159265358979323846;
constexpr double E = 2.71828182845904523536;

std::complex<double> toRadians(const std::complex<double> &value, AngleMode angleMode) {
    if (angleMode == AngleMode::Degrees) {
        return value * PI / 180.0;
    }

    return value;
}

std::complex<double> evaluateFunction(const AstNode &node,
                                      const std::vector<std::complex<double>> &arguments,
                                      AngleMode angleMode) {
    if (node.text == "mod") {
        if (arguments.size() != 2 || arguments[0].imag() != 0 || arguments[1].imag() != 0)
            throw std::runtime_error("mod requires exactly two real arguments");
        return {dentaku::number::realModulo(arguments[0].real(), arguments[1].real()), 0};
    }
    if (node.text == "complex") {
        if (arguments.size() != 2 || arguments[0].imag() != 0 || arguments[1].imag() != 0)
            throw std::runtime_error("complex() requires two real components");
        return {arguments[0].real(), arguments[1].real()};
    }
    if (node.text == "rect") {
        if (arguments.size() != 2 || arguments[0].imag() != 0 || arguments[1].imag() != 0 ||
            arguments[0].real() < 0)
            throw std::runtime_error(
                "rect(magnitude,phase) requires nonnegative real magnitude and real phase");
        return std::polar(arguments[0].real(), toRadians(arguments[1], angleMode).real());
    }
    if (node.text == "parallel") {
        if (arguments.size() < 2 || arguments.size() > 8)
            throw std::runtime_error("parallel() requires 2..8 impedances");
        std::complex<double> admittance = 0;
        for (auto z : arguments) {
            if (z == std::complex<double>(0))
                return 0.;
            admittance += 1. / z;
        }
        if (admittance == std::complex<double>(0))
            throw std::runtime_error("Parallel admittance is zero (open circuit)");
        return 1. / admittance;
    }
    if (arguments.size() != 1) {
        throw std::runtime_error("Complex evaluation requires one function argument");
    }

    const std::complex<double> value = arguments.front();
    if (node.text == "re")
        return {value.real(), 0};
    if (node.text == "im")
        return {value.imag(), 0};
    if (node.text == "conj")
        return std::conj(value);
    if (node.text == "mag")
        return {std::abs(value), 0};
    if (node.text == "arg") {
        if (value == std::complex<double>(0))
            throw std::runtime_error("Phase of zero is undefined");
        return {std::arg(value) * (angleMode == AngleMode::Degrees ? 180. / PI : 1.), 0};
    }

    if (node.text == "sin") {
        return std::sin(toRadians(value, angleMode));
    }

    if (node.text == "cos") {
        return std::cos(toRadians(value, angleMode));
    }

    if (node.text == "tan") {
        return std::tan(toRadians(value, angleMode));
    }
    if (node.text == "asin" || node.text == "acos" || node.text == "atan") {
        // Real inputs use libm directly: the embedded complex atan path can
        // yield NaN even for atan(1+0i). Keep complex continuation outside
        // the real asin/acos domain.
        std::complex<double> result;
        if (value.imag() == 0 && (node.text == "atan" || std::abs(value.real()) <= 1))
            result = node.text == "asin"   ? std::asin(value.real())
                     : node.text == "acos" ? std::acos(value.real())
                                           : std::atan(value.real());
        else
            result = node.text == "asin"   ? std::asin(value)
                     : node.text == "acos" ? std::acos(value)
                                           : std::atan(value);
        return angleMode == AngleMode::Degrees ? result * 180. / PI : result;
    }

    if (node.text == "sqrt") {
        return std::sqrt(value);
    }

    if (node.text == "ln") {
        return std::log(value);
    }

    if (node.text == "log") {
        return std::log10(value);
    }

    if (node.text == "exp") {
        return std::exp(value);
    }

    if (node.text == "abs") {
        return {std::abs(value), 0.0};
    }

    throw std::runtime_error("Unsupported function in complex evaluation: " + node.text);
}

std::string formatReal(double value, int precision) {
    if (value == 0) {
        value = 0.0;
    }

    std::ostringstream stream;
    stream << std::setprecision(precision) << value;
    return stream.str();
}
}

std::complex<double> evaluateComplexAst(const AstNode &node, const ComplexVariableMap &variables,
                                        AngleMode angleMode) {
    switch (node.type) {
    case NodeType::Number:
        return {node.numberValue.toDouble(), 0.0};

    case NodeType::Variable:
        if (node.text == "i") {
            return {0.0, 1.0};
        }

        if (node.text == "pi") {
            return {PI, 0.0};
        }

        if (node.text == "e") {
            return {E, 0.0};
        }

        if (const auto iterator = variables.find(node.text); iterator != variables.end()) {
            return iterator->second;
        }

        throw std::runtime_error("Undefined complex variable: " + node.text);

    case NodeType::UnaryOperation: {
        const auto operand = evaluateComplexAst(*node.left, variables, angleMode);

        if (node.text == "+") {
            return operand;
        }

        if (node.text == "-") {
            return -operand;
        }

        throw std::runtime_error("Unknown unary operator: " + node.text);
    }

    case NodeType::BinaryOperation: {
        const auto left = evaluateComplexAst(*node.left, variables, angleMode);

        const auto right = evaluateComplexAst(*node.right, variables, angleMode);

        if (node.text == "+") {
            return left + right;
        }

        if (node.text == "-") {
            return left - right;
        }

        if (node.text == "*") {
            return left * right;
        }

        if (node.text == "/") {
            if (right == std::complex<double>(0)) {
                throw std::runtime_error("Complex division by zero");
            }

            return left / right;
        }

        if (node.text == "^") {
            if (right.imag() == 0 && std::isfinite(right.real()) && std::abs(right.real()) <= 256 &&
                right.real() == std::floor(right.real())) {
                int exponent = int(right.real());
                auto base = left;
                if (exponent < 0) {
                    if (base == std::complex<double>(0))
                        throw std::runtime_error("Complex division by zero");
                    base = 1. / base;
                    exponent = -exponent;
                }
                std::complex<double> result = 1.;
                while (exponent) {
                    if (exponent & 1)
                        result *= base;
                    exponent >>= 1;
                    if (exponent)
                        base *= base;
                }
                return result;
            }
            return std::pow(left, right);
        }

        throw std::runtime_error("Unsupported binary operator in complex evaluation: " + node.text);
    }

    case NodeType::FunctionCall: {
        std::vector<std::complex<double>> arguments;
        arguments.reserve(node.arguments.size());

        for (const auto &argument : node.arguments) {
            arguments.push_back(evaluateComplexAst(*argument, variables, angleMode));
        }

        return evaluateFunction(node, arguments, angleMode);
    }
    }

    throw std::runtime_error("Unknown AST node type");
}

std::string formatComplex(const std::complex<double> &value, int precision) {
    const double real = value.real() == 0 ? 0.0 : value.real();

    const double imaginary = value.imag() == 0 ? 0.0 : value.imag();

    if (imaginary == 0.0) {
        return formatReal(real, precision);
    }

    if (real == 0.0) {
        if (imaginary == 1.0) {
            return "i";
        }

        if (imaginary == -1.0) {
            return "-i";
        }

        return formatReal(imaginary, precision) + " * i";
    }

    const std::string sign = imaginary < 0.0 ? " - " : " + ";
    const double magnitude = std::abs(imaginary);
    const std::string imaginaryText =
        magnitude == 1.0 ? "i" : formatReal(magnitude, precision) + " * i";

    return formatReal(real, precision) + sign + imaginaryText;
}
