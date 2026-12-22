#include "advanced_integral.hpp"

#include "ast_utils.hpp"
#include "integral.hpp"
#include "simplify.hpp"
#include "../polynomial/polynomial_convert.hpp"

#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {
std::unique_ptr<AstNode> function(const std::string &name, std::unique_ptr<AstNode> argument) {
    std::vector<std::unique_ptr<AstNode>> arguments;
    arguments.push_back(std::move(argument));
    return AstNode::makeFunction(name, std::move(arguments));
}

bool isVariable(const AstNode &node, const std::string &variable) {
    return node.type == NodeType::Variable && node.text == variable;
}

bool isFunctionOf(const AstNode &node, const std::string &name, const std::string &variable) {
    return node.type == NodeType::FunctionCall && node.text == name && node.arguments.size() == 1 &&
           isVariable(*node.arguments.front(), variable);
}

bool isSquareOfVariable(const AstNode &node, const std::string &variable) {
    return node.type == NodeType::BinaryOperation && node.text == "^" &&
           isVariable(*node.left, variable) && node.right->type == NodeType::Number &&
           node.right->numberValue.isExact() && node.right->numberValue.rational() == Rational(2);
}

bool isFunctionOfSquare(const AstNode &node, const std::string &name, const std::string &variable) {
    return node.type == NodeType::FunctionCall && node.text == name && node.arguments.size() == 1 &&
           isSquareOfVariable(*node.arguments.front(), variable);
}

// Integrate c*g'(x)*F(g(x)) when g and the remaining multiplier are exact
// polynomials. This is deliberately limited to one supported outer function.
std::unique_ptr<AstNode> integratePolynomialSubstitution(const AstNode &expression,
                                                         const std::string &variable) {
    const AstNode *outer = nullptr;
    Polynomial weight = Polynomial::constant(Rational(1), variable);
    auto collect = [&](auto &&self, const AstNode &node, int depth) -> bool {
        if (depth > 32)
            return false;
        if (node.type == NodeType::BinaryOperation && node.text == "*" && node.left && node.right)
            return self(self, *node.left, depth + 1) && self(self, *node.right, depth + 1);
        if (node.type == NodeType::FunctionCall && node.arguments.size() == 1 &&
            (node.text == "sin" || node.text == "cos" || node.text == "exp")) {
            if (outer)
                return false;
            outer = &node;
            return true;
        }
        auto p = astToPolynomial(node, variable);
        if (!p || p->degree() > 8 || weight.degree() + p->degree() > 8)
            return false;
        weight *= *p;
        return true;
    };
    try {
        if (!collect(collect, expression, 0) || !outer)
            return nullptr;
        auto g = astToPolynomial(*outer->arguments[0], variable);
        if (!g || g->degree() < 2 || g->degree() > 8)
            return nullptr;
        auto [ratio, remainder] = weight.divide(g->derivative());
        if (!remainder.isZero() || !ratio.isConstant() || ratio.coefficient(0).isZero())
            return nullptr;
        const Rational c = ratio.coefficient(0);
        std::unique_ptr<AstNode> result;
        if (outer->text == "exp")
            result = function("exp", cloneAst(*outer->arguments[0]));
        else if (outer->text == "sin")
            result = AstNode::makeUnary("-", function("cos", cloneAst(*outer->arguments[0])));
        else
            result = function("sin", cloneAst(*outer->arguments[0]));
        if (!c.isOne())
            result = AstNode::makeBinary("*", AstNode::makeRational(c), std::move(result));
        return simplifyFully(std::move(result));
    } catch (const std::overflow_error &) {
        return nullptr;
    }
}

std::unique_ptr<AstNode> integrateRationalPowerSubstitution(const AstNode &expression,
                                                            const std::string &variable) {
    if (expression.type != NodeType::BinaryOperation || expression.text != "/" ||
        !expression.left || !expression.right)
        return nullptr;
    try {
        auto numerator = astToPolynomial(*expression.left, variable);
        if (!numerator || numerator->degree() > 8)
            return nullptr;
        const AstNode *baseNode = expression.right.get();
        Rational denominatorPower(1);
        if (baseNode->type == NodeType::FunctionCall && baseNode->text == "sqrt" &&
            baseNode->arguments.size() == 1) {
            denominatorPower = Rational(1, 2);
            baseNode = baseNode->arguments.front().get();
        } else if (baseNode->type == NodeType::BinaryOperation && baseNode->text == "^" &&
                   baseNode->left && baseNode->right && baseNode->right->type == NodeType::Number &&
                   baseNode->right->numberValue.isExact()) {
            denominatorPower = baseNode->right->numberValue.rational();
            baseNode = baseNode->left.get();
        }
        auto g = astToPolynomial(*baseNode, variable);
        if (!g || g->degree() < 2 || g->degree() > 8 || denominatorPower.numerator() <= 0)
            return nullptr;
        auto [ratio, remainder] = numerator->divide(g->derivative());
        if (!remainder.isZero() || !ratio.isConstant() || ratio.coefficient(0).isZero())
            return nullptr;
        const Rational c = ratio.coefficient(0);
        std::unique_ptr<AstNode> result;
        if (denominatorPower == Rational(1)) {
            result = function("ln", function("abs", cloneAst(*baseNode)));
            if (!c.isOne())
                result = AstNode::makeBinary("*", AstNode::makeRational(c), std::move(result));
        } else {
            const Rational exponent = Rational(1) - denominatorPower;
            const Rational coefficient = c / exponent;
            result = AstNode::makeBinary("^", cloneAst(*baseNode), AstNode::makeRational(exponent));
            if (!coefficient.isOne())
                result =
                    AstNode::makeBinary("*", AstNode::makeRational(coefficient), std::move(result));
        }
        return simplifyFully(std::move(result));
    } catch (const std::overflow_error &) {
        return nullptr;
    }
}

std::unique_ptr<AstNode> integrateByPartsPattern(const AstNode &left, const AstNode &right,
                                                 const std::string &variable) {
    const AstNode *x = nullptr;
    const AstNode *other = nullptr;

    if (isVariable(left, variable)) {
        x = &left;
        other = &right;
    } else if (isVariable(right, variable)) {
        x = &right;
        other = &left;
    }

    if (!x || !other) {
        return nullptr;
    }

    if (isFunctionOf(*other, "sin", variable)) {
        auto first = AstNode::makeUnary(
            "-", AstNode::makeBinary("*", cloneAst(*x),
                                     function("cos", AstNode::makeVariable(variable))));

        return AstNode::makeBinary("+", std::move(first),
                                   function("sin", AstNode::makeVariable(variable)));
    }

    if (isFunctionOf(*other, "cos", variable)) {
        return AstNode::makeBinary(
            "+",
            AstNode::makeBinary("*", cloneAst(*x),
                                function("sin", AstNode::makeVariable(variable))),
            function("cos", AstNode::makeVariable(variable)));
    }

    if (isFunctionOf(*other, "exp", variable)) {
        return AstNode::makeBinary(
            "-",
            AstNode::makeBinary("*", cloneAst(*x),
                                function("exp", AstNode::makeVariable(variable))),
            function("exp", AstNode::makeVariable(variable)));
    }

    if (isFunctionOf(*other, "ln", variable)) {
        auto logarithmicTerm = AstNode::makeBinary(
            "*",
            AstNode::makeBinary(
                "/",
                AstNode::makeBinary("^", AstNode::makeVariable(variable), AstNode::makeInteger(2)),
                AstNode::makeInteger(2)),
            function("ln", AstNode::makeVariable(variable)));

        auto polynomialTerm = AstNode::makeBinary(
            "/", AstNode::makeBinary("^", AstNode::makeVariable(variable), AstNode::makeInteger(2)),
            AstNode::makeInteger(4));

        return AstNode::makeBinary("-", std::move(logarithmicTerm), std::move(polynomialTerm));
    }

    return nullptr;
}

std::unique_ptr<AstNode> integrateSubstitutionPattern(const AstNode &left, const AstNode &right,
                                                      const std::string &variable) {
    const AstNode *x = nullptr;
    const AstNode *functionNode = nullptr;

    if (isVariable(left, variable)) {
        x = &left;
        functionNode = &right;
    } else if (isVariable(right, variable)) {
        x = &right;
        functionNode = &left;
    }

    if (!x || !functionNode) {
        return nullptr;
    }

    if (isFunctionOfSquare(*functionNode, "exp", variable)) {
        return AstNode::makeBinary("/", cloneAst(*functionNode), AstNode::makeInteger(2));
    }

    if (isFunctionOfSquare(*functionNode, "cos", variable)) {
        return AstNode::makeBinary("/", function("sin", cloneAst(*functionNode->arguments.front())),
                                   AstNode::makeInteger(2));
    }

    if (isFunctionOfSquare(*functionNode, "sin", variable)) {
        return AstNode::makeUnary(
            "-",
            AstNode::makeBinary("/", function("cos", cloneAst(*functionNode->arguments.front())),
                                AstNode::makeInteger(2)));
    }

    return nullptr;
}
}

std::unique_ptr<AstNode> integrateSubstitution(const AstNode &expression,
                                               const std::string &variable) {
    if (auto result = integratePolynomialSubstitution(expression, variable))
        return result;
    return integrateRationalPowerSubstitution(expression, variable);
}

std::unique_ptr<AstNode> integratePolynomialFunction(const AstNode &expression,
                                                     const std::string &variable) {
    Polynomial polynomial = Polynomial::constant(Rational(1), variable);
    const AstNode *transcendental = nullptr;
    auto collect = [&](auto &&self, const AstNode &node, int depth) -> bool {
        if (depth > 32)
            return false;
        if (node.type == NodeType::BinaryOperation && node.text == "*" && node.left && node.right)
            return self(self, *node.left, depth + 1) && self(self, *node.right, depth + 1);
        if (node.type == NodeType::FunctionCall &&
            (node.text == "sin" || node.text == "cos" || node.text == "exp") &&
            node.arguments.size() == 1 && node.arguments[0]) {
            if (transcendental)
                return false;
            transcendental = &node;
            return true;
        }
        auto factor = astToPolynomial(node, variable);
        if (!factor || factor->degree() > 8 || polynomial.degree() + factor->degree() > 8)
            return false;
        polynomial *= *factor;
        return true;
    };
    try {
        if (!collect(collect, expression, 0) || !transcendental)
            return nullptr;
        auto argument = astToPolynomial(*transcendental->arguments[0], variable);
        if (!argument || argument->degree() != 1)
            return nullptr;
        Rational slope = argument->coefficient(1);
        if (slope.isZero())
            return nullptr;
        Polynomial sine(variable), cosine(variable), exponential(variable);
        auto derivative = polynomial;
        std::string current = transcendental->text;
        Rational weight(1);
        while (!derivative.isZero()) {
            bool negative = current == "sin";
            Rational primitive = (negative ? Rational(-1) : Rational(1)) / slope;
            current = current == "sin" ? "cos" : current == "cos" ? "sin" : "exp";
            auto term = derivative.scaled(weight * primitive);
            if (current == "sin")
                sine += term;
            else if (current == "cos")
                cosine += term;
            else
                exponential += term;
            weight = -(weight * primitive);
            derivative = derivative.derivative();
        }
        std::unique_ptr<AstNode> result;
        auto append = [&](const Polynomial &coefficient, const char *name) {
            if (coefficient.isZero())
                return;
            auto term = function(name, cloneAst(*transcendental->arguments[0]));
            if (!coefficient.isConstant() || !coefficient.coefficient(0).isOne())
                term = AstNode::makeBinary("*", polynomialToAst(coefficient), std::move(term));
            result = result ? AstNode::makeBinary("+", std::move(result), std::move(term))
                            : std::move(term);
        };
        append(cosine, "cos");
        append(sine, "sin");
        append(exponential, "exp");
        return result ? std::move(result) : AstNode::makeInteger(0);
    } catch (const std::overflow_error &) {
        return nullptr; // Let the general CAS handle coefficients outside fixed-width rationals.
    }
}

std::unique_ptr<AstNode> integrateAdvanced(const AstNode &expression, const std::string &variable) {
    try {
        return integrateAst(expression, variable);
    } catch (const std::runtime_error &) {
    }

    if (expression.type == NodeType::BinaryOperation && expression.text == "*" && expression.left &&
        expression.right) {
        if (auto result =
                integrateSubstitutionPattern(*expression.left, *expression.right, variable)) {
            return simplifyFully(std::move(result));
        }

        if (auto result = integrateByPartsPattern(*expression.left, *expression.right, variable)) {
            return simplifyFully(std::move(result));
        }
    }

    if (auto result = integratePolynomialFunction(expression, variable))
        return result;

    if (auto result = integrateSubstitution(expression, variable))
        return result;

    throw std::runtime_error("Unsupported expression: no symbolic integration rule matched");
}
