#include "integral.hpp"

#include "ast_utils.hpp"
#include "radical.hpp"
#include "simplify.hpp"
#include "../complex_evaluator.hpp"
#include "../polynomial/polynomial.hpp"
#include "../polynomial/polynomial_convert.hpp"

#include <cmath>
#include <complex>
#include <cstddef>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {
bool containsVariable(const AstNode &node, const std::string &variable) {
    if (node.type == NodeType::Variable) {
        return node.text == variable;
    }

    if (node.left && containsVariable(*node.left, variable)) {
        return true;
    }

    if (node.right && containsVariable(*node.right, variable)) {
        return true;
    }

    for (const auto &argument : node.arguments) {
        if (containsVariable(*argument, variable)) {
            return true;
        }
    }

    return false;
}

std::unique_ptr<AstNode> makeFunction(const std::string &name, std::unique_ptr<AstNode> argument) {
    std::vector<std::unique_ptr<AstNode>> arguments;
    arguments.push_back(std::move(argument));

    return AstNode::makeFunction(name, std::move(arguments));
}

Polynomial integratePolynomial(const Polynomial &polynomial) {
    Polynomial antiderivative(polynomial.variable());

    for (const auto &[degree, coefficient] : polynomial.terms()) {
        const int integratedDegree = degree + 1;

        antiderivative += Polynomial::monomial(coefficient / Rational(integratedDegree),
                                               integratedDegree, polynomial.variable());
    }

    return antiderivative;
}

std::unique_ptr<AstNode> integrateRecursively(const AstNode &expression,
                                              const std::string &variable) {
    if (const auto polynomial = astToPolynomial(expression, variable)) {
        return polynomialToAst(integratePolynomial(*polynomial));
    }

    if (!containsVariable(expression, variable)) {
        return AstNode::makeBinary("*", cloneAst(expression), AstNode::makeVariable(variable));
    }

    if (expression.type == NodeType::BinaryOperation && expression.left && expression.right) {
        if (expression.text == "+" || expression.text == "-") {
            return AstNode::makeBinary(expression.text,
                                       integrateRecursively(*expression.left, variable),
                                       integrateRecursively(*expression.right, variable));
        }

        if (expression.text == "*") {
            const bool leftIsConstant = !containsVariable(*expression.left, variable);

            const bool rightIsConstant = !containsVariable(*expression.right, variable);

            if (leftIsConstant) {
                return AstNode::makeBinary("*", cloneAst(*expression.left),
                                           integrateRecursively(*expression.right, variable));
            }

            if (rightIsConstant) {
                return AstNode::makeBinary("*", cloneAst(*expression.right),
                                           integrateRecursively(*expression.left, variable));
            }
        }

        const bool isReciprocalOfVariable =
            expression.text == "/" && expression.left->type == NodeType::Number &&
            expression.left->numberValue.isExact() &&
            expression.left->numberValue.rational().isOne() &&
            expression.right->type == NodeType::Variable && expression.right->text == variable;

        if (isReciprocalOfVariable) {
            return makeFunction("ln", makeFunction("abs", AstNode::makeVariable(variable)));
        }
    }

    if (expression.type == NodeType::FunctionCall && expression.arguments.size() == 1 &&
        expression.arguments[0]->type == NodeType::Variable &&
        expression.arguments[0]->text == variable) {
        if (expression.text == "sin") {
            return AstNode::makeUnary("-", makeFunction("cos", AstNode::makeVariable(variable)));
        }

        if (expression.text == "cos") {
            return makeFunction("sin", AstNode::makeVariable(variable));
        }

        if (expression.text == "exp") {
            return makeFunction("exp", AstNode::makeVariable(variable));
        }
    }

    throw std::runtime_error("Unsupported expression: cannot integrate symbolically");
}

std::complex<double> evaluateAt(const AstNode &expression, const std::string &variable,
                                const std::complex<double> &value) {
    ComplexVariableMap variables;
    variables.emplace(variable, value);

    return evaluateComplexAst(expression, variables, AngleMode::Radians);
}

std::unique_ptr<AstNode> makeApproximateValue(const std::complex<double> &value) {
    if (std::abs(value.imag()) < 1.0e-12) {
        return AstNode::makeApproximate(value.real());
    }

    std::vector<std::unique_ptr<AstNode>> components;
    components.push_back(AstNode::makeApproximate(value.real()));
    components.push_back(AstNode::makeApproximate(value.imag()));

    return AstNode::makeFunction("complex", std::move(components));
}
}

std::unique_ptr<AstNode> integrateAst(const AstNode &expression, const std::string &variable) {
    auto result = integrateRecursively(expression, variable);
    result = simplifyFully(std::move(result));
    result = simplifyRadicals(std::move(result));

    return simplifyFully(std::move(result));
}

std::unique_ptr<AstNode> evaluateDefiniteIntegral(const AstNode &expression,
                                                  const std::string &variable,
                                                  const AstNode &lowerBound,
                                                  const AstNode &upperBound) {
    auto antiderivative = integrateAst(expression, variable);

    const std::complex<double> lower = evaluateComplexAst(lowerBound, {}, AngleMode::Radians);

    const std::complex<double> upper = evaluateComplexAst(upperBound, {}, AngleMode::Radians);

    const std::complex<double> value =
        evaluateAt(*antiderivative, variable, upper) - evaluateAt(*antiderivative, variable, lower);

    return makeApproximateValue(value);
}
