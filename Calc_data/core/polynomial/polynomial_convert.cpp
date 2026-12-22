#include "polynomial_convert.hpp"
#include <limits>
namespace {
std::optional<Polynomial> convert(const AstNode &n, const std::string &v) {
    if (n.type == NodeType::Number) {
        if (!n.numberValue.isExact())
            return std::nullopt;
        return Polynomial::constant(n.numberValue.rational(), v);
    }
    if (n.type == NodeType::Variable) {
        if (n.text != v)
            return std::nullopt;
        return Polynomial::monomial(Rational(1), 1, v);
    }
    if (n.type == NodeType::UnaryOperation && n.left) {
        auto p = convert(*n.left, v);
        if (!p)
            return std::nullopt;
        if (n.text == "-")
            return Polynomial::constant(Rational(-1), v) * (*p);
        if (n.text == "+")
            return p;
        return std::nullopt;
    }
    if (n.type != NodeType::BinaryOperation || !n.left || !n.right)
        return std::nullopt;
    auto a = convert(*n.left, v), b = convert(*n.right, v);
    if (n.text == "+" && a && b) {
        return *a + *b;
    }

    if (n.text == "-" && a && b) {
        return *a - *b;
    }

    if (n.text == "*" && a && b) {
        return *a * *b;
    }
    if (n.text == "/" && a && b && b->degree() == 0 && !b->coefficient(0).isZero())
        return *a * Polynomial::constant(Rational(1) / b->coefficient(0), v);
    if (n.text == "^" && a && n.right->type == NodeType::Number && n.right->numberValue.isExact() &&
        n.right->numberValue.rational().isInteger()) {
        auto e = n.right->numberValue.rational().numerator();
        if (e >= 0 && e <= 32)
            return a->pow(static_cast<unsigned>(e));
    }
    return std::nullopt;
}
std::unique_ptr<AstNode> termAst(const Rational &c, int degree, const std::string &v) {
    Rational mag = c < Rational(0) ? -c : c;
    std::unique_ptr<AstNode> base;
    if (degree == 0)
        base = AstNode::makeRational(mag);
    else {
        base = AstNode::makeVariable(v);
        if (degree != 1)
            base = AstNode::makeBinary("^", std::move(base), AstNode::makeInteger(degree));
        if (!mag.isOne())
            base = AstNode::makeBinary("*", AstNode::makeRational(mag), std::move(base));
    }
    return base;
}
}
std::optional<Polynomial> astToPolynomial(const AstNode &n, const std::string &v) {
    return convert(n, v);
}
std::unique_ptr<AstNode> polynomialToAst(const Polynomial &p) {
    std::unique_ptr<AstNode> result;
    for (auto &[d, c] : p.terms()) {
        bool neg = c < Rational(0);
        auto t = termAst(c, d, p.variable());
        if (!result)
            result = neg ? AstNode::makeUnary("-", std::move(t)) : std::move(t);
        else
            result = AstNode::makeBinary(neg ? "-" : "+", std::move(result), std::move(t));
    }
    return result ? std::move(result) : AstNode::makeInteger(0);
}
