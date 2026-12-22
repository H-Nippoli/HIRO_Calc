#include "evaluator.hpp"
#include "number/modulo.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
constexpr double PI = 3.14159265358979323846;
constexpr double E = 2.71828182845904523536;

double toRadians(double value, AngleMode mode) {
    if (mode == AngleMode::Degrees) {
        return value * PI / 180.0;
    }

    return value;
}

double requireOneArgument(const AstNode &node, const std::vector<double> &arguments) {
    if (arguments.size() != 1) {
        throw std::runtime_error("Function '" + node.text + "' expects exactly one argument");
    }

    return arguments[0];
}

double evaluateFunction(const AstNode &node, const std::vector<double> &arguments,
                        AngleMode angleMode) {
    if (node.text == "mod") {
        if (arguments.size() != 2)
            throw std::runtime_error("mod requires exactly two arguments");
        return dentaku::number::realModulo(arguments[0], arguments[1]);
    }
    const double x = requireOneArgument(node, arguments);

    if (node.text == "sin") {
        return std::sin(toRadians(x, angleMode));
    }

    if (node.text == "cos") {
        return std::cos(toRadians(x, angleMode));
    }

    if (node.text == "tan") {
        return std::tan(toRadians(x, angleMode));
    }

    if (node.text == "asin") {
        const double result = std::asin(x);

        return angleMode == AngleMode::Degrees ? result * 180.0 / PI : result;
    }

    if (node.text == "acos") {
        const double result = std::acos(x);

        return angleMode == AngleMode::Degrees ? result * 180.0 / PI : result;
    }

    if (node.text == "atan") {
        const double result = std::atan(x);

        return angleMode == AngleMode::Degrees ? result * 180.0 / PI : result;
    }

    if (node.text == "sqrt") {
        if (x < 0.0) {
            throw std::runtime_error("sqrt domain error");
        }

        return std::sqrt(x);
    }

    if (node.text == "log") {
        if (x <= 0.0) {
            throw std::runtime_error("log domain error");
        }

        return std::log10(x);
    }

    if (node.text == "ln") {
        if (x <= 0.0) {
            throw std::runtime_error("ln domain error");
        }

        return std::log(x);
    }

    if (node.text == "abs") {
        return std::abs(x);
    }

    if (node.text == "exp") {
        return std::exp(x);
    }

    throw std::runtime_error("Unknown function: " + node.text);
}
}

double evaluateAst(const AstNode &node, const VariableMap &variables, AngleMode angleMode) {
    switch (node.type) {
    case NodeType::Number:
        return node.numberValue.toDouble();

    case NodeType::Variable: {
        if (node.text == "pi") {
            return PI;
        }

        if (node.text == "e") {
            return E;
        }

        const auto value = variables.find(node.text);

        if (value == variables.end()) {
            throw std::runtime_error("Undefined variable: " + node.text);
        }

        return value->second;
    }

    case NodeType::UnaryOperation: {
        const double operand = evaluateAst(*node.left, variables, angleMode);

        if (node.text == "+") {
            return operand;
        }

        if (node.text == "-") {
            return -operand;
        }

        throw std::runtime_error("Unknown unary operator: " + node.text);
    }

    case NodeType::BinaryOperation: {
        const double left = evaluateAst(*node.left, variables, angleMode);

        const double right = evaluateAst(*node.right, variables, angleMode);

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
            if (right == 0.0) {
                throw std::runtime_error("Division by zero");
            }

            return left / right;
        }

        if (node.text == "^") {
            return std::pow(left, right);
        }

        throw std::runtime_error("Unknown binary operator: " + node.text);
    }

    case NodeType::FunctionCall: {
        std::vector<double> arguments;
        arguments.reserve(node.arguments.size());

        for (const auto &argument : node.arguments) {
            arguments.push_back(evaluateAst(*argument, variables, angleMode));
        }

        return evaluateFunction(node, arguments, angleMode);
    }
    }

    throw std::runtime_error("Unknown AST node type");
}
