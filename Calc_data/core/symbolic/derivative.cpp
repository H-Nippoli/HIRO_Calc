#include "derivative.hpp"

#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "ast_utils.hpp"
#include "simplify.hpp"

namespace {
std::unique_ptr<AstNode> number(std::int64_t value) {
    return AstNode::makeInteger(value);
}

std::unique_ptr<AstNode> unary(const std::string &operation, std::unique_ptr<AstNode> operand) {
    return AstNode::makeUnary(operation, std::move(operand));
}

std::unique_ptr<AstNode> binary(const std::string &operation, std::unique_ptr<AstNode> left,
                                std::unique_ptr<AstNode> right) {
    return AstNode::makeBinary(operation, std::move(left), std::move(right));
}

std::unique_ptr<AstNode> function(const std::string &name, std::unique_ptr<AstNode> argument) {
    std::vector<std::unique_ptr<AstNode>> arguments;
    arguments.push_back(std::move(argument));

    return AstNode::makeFunction(name, std::move(arguments));
}

const AstNode &requireSingleArgument(const AstNode &node) {
    if (node.arguments.size() != 1) {
        throw std::runtime_error("Differentiation of function '" + node.text +
                                 "' requires exactly one argument");
    }

    return *node.arguments[0];
}

std::unique_ptr<AstNode> differentiateProduct(const AstNode &node, const std::string &variable) {
    // (u * v)' = u' * v + u * v'

    auto leftTerm = binary("*", differentiate(*node.left, variable), cloneAst(*node.right));

    auto rightTerm = binary("*", cloneAst(*node.left), differentiate(*node.right, variable));

    return binary("+", std::move(leftTerm), std::move(rightTerm));
}

std::unique_ptr<AstNode> differentiateQuotient(const AstNode &node, const std::string &variable) {
    // (u / v)' = (u'v - uv') / v^2

    auto numeratorLeft = binary("*", differentiate(*node.left, variable), cloneAst(*node.right));

    auto numeratorRight = binary("*", cloneAst(*node.left), differentiate(*node.right, variable));

    auto numerator = binary("-", std::move(numeratorLeft), std::move(numeratorRight));

    auto denominator = binary("^", cloneAst(*node.right), number(2));

    return binary("/", std::move(numerator), std::move(denominator));
}

std::unique_ptr<AstNode> differentiatePower(const AstNode &node, const std::string &variable) {
    const AstNode &base = *node.left;
    const AstNode &exponent = *node.right;

    /*
     * u^n の形
     *
     * (u^n)' = n * u^(n - 1) * u'
     */
    if (exponent.type == NodeType::Number) {
        // Preserve exact rational exponents and constants throughout symbolic differentiation.
        auto coefficient = cloneAst(exponent);

        auto reducedPower =
            binary("^", cloneAst(base),
                   exponent.numberValue.isExact()
                       ? AstNode::makeRational(exponent.numberValue.rational() - Rational(1))
                       : AstNode::makeApproximate(exponent.numberValue.toDouble() - 1.0));

        auto baseDerivative = differentiate(base, variable);

        return binary("*", binary("*", std::move(coefficient), std::move(reducedPower)),
                      std::move(baseDerivative));
    }

    /*
     * 一般の u^v
     *
     * (u^v)' =
     * u^v * (v' * ln(u) + v * u' / u)
     */
    auto firstTerm = binary("*", differentiate(exponent, variable), function("ln", cloneAst(base)));

    auto secondTerm =
        binary("*", cloneAst(exponent), binary("/", differentiate(base, variable), cloneAst(base)));

    auto factor = binary("+", std::move(firstTerm), std::move(secondTerm));

    return binary("*", cloneAst(node), std::move(factor));
}

std::unique_ptr<AstNode> differentiateFunction(const AstNode &node, const std::string &variable) {
    const AstNode &argument = requireSingleArgument(node);

    auto argumentDerivative = differentiate(argument, variable);

    if (node.text == "sin") {
        return binary("*", function("cos", cloneAst(argument)), std::move(argumentDerivative));
    }

    if (node.text == "cos") {
        auto negativeSin = unary("-", function("sin", cloneAst(argument)));

        return binary("*", std::move(negativeSin), std::move(argumentDerivative));
    }

    if (node.text == "tan") {
        auto denominator = binary("^", function("cos", cloneAst(argument)), number(2));

        return binary("/", std::move(argumentDerivative), std::move(denominator));
    }

    if (node.text == "ln") {
        return binary("/", std::move(argumentDerivative), cloneAst(argument));
    }

    if (node.text == "log") {
        auto denominator = binary("*", cloneAst(argument), function("ln", number(10)));

        return binary("/", std::move(argumentDerivative), std::move(denominator));
    }

    if (node.text == "sqrt") {
        auto denominator = binary("*", number(2), function("sqrt", cloneAst(argument)));

        return binary("/", std::move(argumentDerivative), std::move(denominator));
    }

    if (node.text == "exp") {
        return binary("*", function("exp", cloneAst(argument)), std::move(argumentDerivative));
    }

    throw std::runtime_error("Differentiation is not implemented for function: " + node.text);
}
}

std::unique_ptr<AstNode> differentiate(const AstNode &node, const std::string &variable) {
    std::unique_ptr<AstNode> result;

    switch (node.type) {
    case NodeType::Number:
        result = number(0);
        break;

    case NodeType::Variable:
        result = number(node.text == variable ? 1 : 0);
        break;

    case NodeType::UnaryOperation:
        if (node.text == "+") {
            result = differentiate(*node.left, variable);
        } else if (node.text == "-") {
            result = unary("-", differentiate(*node.left, variable));
        } else {
            throw std::runtime_error("Unknown unary operator: " + node.text);
        }

        break;

    case NodeType::BinaryOperation:
        if (node.text == "+") {
            result = binary("+", differentiate(*node.left, variable),
                            differentiate(*node.right, variable));
        } else if (node.text == "-") {
            result = binary("-", differentiate(*node.left, variable),
                            differentiate(*node.right, variable));
        } else if (node.text == "*") {
            result = differentiateProduct(node, variable);
        } else if (node.text == "/") {
            result = differentiateQuotient(node, variable);
        } else if (node.text == "^") {
            result = differentiatePower(node, variable);
        } else {
            throw std::runtime_error("Unknown binary operator: " + node.text);
        }

        break;

    case NodeType::FunctionCall:
        result = differentiateFunction(node, variable);
        break;
    }

    return simplifyAst(std::move(result));
}