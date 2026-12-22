#include "simplify.hpp"
#include "ast_utils.hpp"
#include <cmath>
#include <stdexcept>
namespace {
bool exact(const AstNode &n) {
    return n.type == NodeType::Number && n.numberValue.isExact();
}
bool val(const AstNode &n, std::int64_t v) {
    return exact(n) && n.numberValue.rational() == Rational(v);
}
std::unique_ptr<AstNode> fold(const std::string &op, const AstNode &a, const AstNode &b) {
    if (exact(a) && exact(b)) {
        auto x = a.numberValue.rational(), y = b.numberValue.rational();
        if (op == "+")
            return AstNode::makeRational(x + y);
        if (op == "-")
            return AstNode::makeRational(x - y);
        if (op == "*")
            return AstNode::makeRational(x * y);
        if (op == "/")
            return AstNode::makeRational(x / y);
        if (op == "^" && y.isInteger() && y.numerator() >= 0 && y.numerator() <= 63)
            return AstNode::makeRational(x.pow(static_cast<unsigned>(y.numerator())));
    }
    if (a.type == NodeType::Number && b.type == NodeType::Number) {
        double x = a.numberValue.toDouble(), y = b.numberValue.toDouble();
        if (op == "+")
            return AstNode::makeApproximate(x + y);
        if (op == "-")
            return AstNode::makeApproximate(x - y);
        if (op == "*")
            return AstNode::makeApproximate(x * y);
        if (op == "/")
            return AstNode::makeApproximate(x / y);
        if (op == "^")
            return AstNode::makeApproximate(std::pow(x, y));
    }
    return nullptr;
}
std::unique_ptr<AstNode> once(std::unique_ptr<AstNode> n) {
    if (!n)
        return n;
    if (n->type == NodeType::UnaryOperation) {
        n->left = simplifyAst(std::move(n->left));
        if (n->text == "+")
            return std::move(n->left);
        if (n->text == "-") {
            if (n->left->type == NodeType::Number) {
                if (exact(*n->left))
                    return AstNode::makeRational(-n->left->numberValue.rational());
                return AstNode::makeApproximate(-n->left->numberValue.toDouble());
            }
            if (n->left->type == NodeType::UnaryOperation && n->left->text == "-")
                return std::move(n->left->left);
        }
        return n;
    }
    if (n->type == NodeType::FunctionCall) {
        for (auto &a : n->arguments)
            a = simplifyAst(std::move(a));
        return n;
    }
    if (n->type != NodeType::BinaryOperation)
        return n;
    n->left = simplifyAst(std::move(n->left));
    n->right = simplifyAst(std::move(n->right));
    if (auto f = fold(n->text, *n->left, *n->right))
        return f;
    if (n->text == "+") {
        if (val(*n->left, 0))
            return std::move(n->right);
        if (val(*n->right, 0))
            return std::move(n->left);
    }
    if (n->text == "-") {
        if (val(*n->right, 0))
            return std::move(n->left);
        if (val(*n->left, 0))
            return simplifyAst(AstNode::makeUnary("-", std::move(n->right)));
        if (astEquals(*n->left, *n->right))
            return AstNode::makeInteger(0);
    }
    if (n->text == "*") {
        if (val(*n->left, 0) || val(*n->right, 0))
            return AstNode::makeInteger(0);
        if (val(*n->left, 1))
            return std::move(n->right);
        if (val(*n->right, 1))
            return std::move(n->left);

        if (n->right->type == NodeType::Number && n->left->type != NodeType::Number) {
            return AstNode::makeBinary("*", std::move(n->right), std::move(n->left));
        }
        bool ln = n->left->type == NodeType::UnaryOperation && n->left->text == "-";
        bool rn = n->right->type == NodeType::UnaryOperation && n->right->text == "-";
        if (ln || rn) {
            auto l = ln ? std::move(n->left->left) : std::move(n->left);
            auto r = rn ? std::move(n->right->left) : std::move(n->right);
            auto p = simplifyAst(AstNode::makeBinary("*", std::move(l), std::move(r)));
            return ln == rn ? std::move(p) : simplifyAst(AstNode::makeUnary("-", std::move(p)));
        }
        if (astEquals(*n->left, *n->right))
            return AstNode::makeBinary("^", std::move(n->left), AstNode::makeInteger(2));
        if (n->right->type == NodeType::BinaryOperation && n->right->text == "/" &&
            val(*n->right->left, 1) && astEquals(*n->left, *n->right->right))
            return AstNode::makeInteger(1);
    }
    if (n->text == "/") {
        if (val(*n->right, 0))
            throw std::domain_error("Division by zero");
        if (val(*n->left, 0))
            return AstNode::makeInteger(0);
        if (val(*n->right, 1))
            return std::move(n->left);
        if (astEquals(*n->left, *n->right))
            return AstNode::makeInteger(1);

        if (n->left->type == NodeType::UnaryOperation && n->left->text == "-") {
            auto positiveQuotient = simplifyAst(
                AstNode::makeBinary("/", std::move(n->left->left), std::move(n->right)));
            return simplifyAst(AstNode::makeUnary("-", std::move(positiveQuotient)));
        }

        const bool coefficientDivision = n->left->type == NodeType::BinaryOperation &&
                                         n->left->text == "*" && exact(*n->left->left) &&
                                         exact(*n->right);

        if (coefficientDivision) {
            Rational coefficient =
                n->left->left->numberValue.rational() / n->right->numberValue.rational();
            auto expression = std::move(n->left->right);
            if (coefficient.isOne())
                return expression;
            if (coefficient == Rational(-1))
                return simplifyAst(AstNode::makeUnary("-", std::move(expression)));
            return AstNode::makeBinary("*", AstNode::makeRational(coefficient),
                                       std::move(expression));
        }
    }
    if (n->text == "^") {
        if (val(*n->right, 0))
            return AstNode::makeInteger(1);
        if (val(*n->right, 1))
            return std::move(n->left);
    }
    return n;
}
}
std::unique_ptr<AstNode> simplifyAst(std::unique_ptr<AstNode> n) {
    return once(std::move(n));
}
std::unique_ptr<AstNode> simplifyFully(std::unique_ptr<AstNode> n, std::size_t max) {
    for (std::size_t i = 0; i < max; ++i) {
        auto before = cloneAst(*n);
        n = simplifyAst(std::move(n));
        if (astEquals(*before, *n))
            return n;
    }
    throw std::runtime_error("Simplification did not converge");
}
