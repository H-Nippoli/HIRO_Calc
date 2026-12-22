#include "ast.hpp"

std::unique_ptr<AstNode> AstNode::makeDecimal(const std::string &value) {
    auto node = std::make_unique<AstNode>();
    node->numberValue = NumericValue::decimal(value);
    return node;
}
#include <iostream>
#include <cmath>
#include <iomanip>
#include <sstream>
#include <utility>
std::unique_ptr<AstNode> AstNode::makeNumber(double v) {
    return makeApproximate(v);
}
std::unique_ptr<AstNode> AstNode::makeInteger(std::int64_t v) {
    return makeRational(Rational(v));
}
std::unique_ptr<AstNode> AstNode::makeRational(const Rational &v) {
    auto n = std::make_unique<AstNode>();
    n->type = NodeType::Number;
    n->numberValue = NumericValue(v);
    return n;
}
std::unique_ptr<AstNode> AstNode::makeApproximate(double v) {
    auto n = std::make_unique<AstNode>();
    n->type = NodeType::Number;
    n->numberValue = NumericValue::approximate(v);
    return n;
}
std::unique_ptr<AstNode> AstNode::makeVariable(const std::string &s) {
    auto n = std::make_unique<AstNode>();
    n->type = NodeType::Variable;
    n->text = s;
    return n;
}
std::unique_ptr<AstNode> AstNode::makeUnary(const std::string &s, std::unique_ptr<AstNode> a) {
    auto n = std::make_unique<AstNode>();
    n->type = NodeType::UnaryOperation;
    n->text = s;
    n->left = std::move(a);
    return n;
}
std::unique_ptr<AstNode> AstNode::makeBinary(const std::string &s, std::unique_ptr<AstNode> a,
                                             std::unique_ptr<AstNode> b) {
    auto n = std::make_unique<AstNode>();
    n->type = NodeType::BinaryOperation;
    n->text = s;
    n->left = std::move(a);
    n->right = std::move(b);
    return n;
}
std::unique_ptr<AstNode> AstNode::makeFunction(const std::string &s,
                                               std::vector<std::unique_ptr<AstNode>> a) {
    auto n = std::make_unique<AstNode>();
    n->type = NodeType::FunctionCall;
    n->text = s;
    n->arguments = std::move(a);
    return n;
}
namespace {
std::string formatNumber(double value) {
    std::ostringstream stream;
    stream << std::setprecision(15) << value;
    return stream.str();
}
int prec(const AstNode &n) {
    if (n.type == NodeType::Number) {
        if (n.numberValue.kind() == NumberKind::ExactRational) {
            const auto &value = n.numberValue.rational();
            if (value.denominator() != 1)
                return 20;
            return value.numerator() < 0 ? 30 : 100;
        }
        const auto value = n.numberValue.toString();
        return !value.empty() && value.front() == '-' ? 30 : 100;
    }
    if (n.type == NodeType::Variable || n.type == NodeType::FunctionCall)
        return 100;
    if (n.type == NodeType::UnaryOperation)
        return 30;
    if (n.text == "=")
        return 5;
    if (n.text == "+" || n.text == "-")
        return 10;
    if (n.text == "*" || n.text == "/")
        return 20;
    if (n.text == "^")
        return 40;
    return 0;
}
std::string render(const AstNode &n, int parent) {
    std::string r;
    switch (n.type) {
    case NodeType::Number:
        r = n.numberValue.toString();
        break;
    case NodeType::Variable:
        r = n.text;
        break;
    case NodeType::UnaryOperation:
        r = n.text + render(*n.left, prec(n));
        break;
    case NodeType::BinaryOperation: {
        int p = prec(n), lp = p, rp = p;
        if (n.text == "^") {
            lp = p + 1;
            rp = p - 1;
        } else if (n.text == "-" || n.text == "/")
            rp = p + 1;
        r = render(*n.left, lp) + " " + n.text + " " + render(*n.right, rp);
        break;
    }
    case NodeType::FunctionCall: {
        if (n.text == "complex" && n.arguments.size() == 2 &&
            n.arguments[0]->type == NodeType::Number && n.arguments[1]->type == NodeType::Number) {
            const double real = n.arguments[0]->numberValue.toDouble();
            const double imag = n.arguments[1]->numberValue.toDouble();
            if (real == 0) {
                if (imag == 1.0)
                    r = "i";
                else if (imag == -1.0)
                    r = "-i";
                else
                    r = formatNumber(imag) + " * i";
            } else {
                r = formatNumber(real) + (imag < 0.0 ? " - " : " + ") +
                    formatNumber(std::abs(imag)) + " * i";
            }
            const int complexPrecedence =
                real == 0 ? (imag == 1 || imag == -1 ? (imag == 1 ? 100 : 30) : 20) : 10;
            if (parent > complexPrecedence)
                r = "(" + r + ")";
            break;
        }
        const bool setLiteral = n.text == "set";
        const bool arrayLiteral = n.text == "array";
        r = arrayLiteral ? "[" : setLiteral ? "{" : n.text + "(";
        for (std::size_t i = 0; i < n.arguments.size(); ++i) {
            if (i)
                r += ", ";
            r += render(*n.arguments[i], 0);
        }
        r += arrayLiteral ? "]" : setLiteral ? "}" : ")";
        break;
    }
    }
    return prec(n) < parent ? "(" + r + ")" : r;
}
std::string label(const AstNode &n) {
    if (n.type == NodeType::Number)
        return "Number: " + n.numberValue.toString();
    if (n.type == NodeType::Variable)
        return "Variable: " + n.text;
    if (n.type == NodeType::UnaryOperation)
        return "Unary: " + n.text;
    if (n.type == NodeType::BinaryOperation)
        return "Binary: " + n.text;
    return "Function: " + n.text;
}
}
std::string astToString(const AstNode &n) {
    return render(n, 0);
}
void printAstTree(const AstNode &n, const std::string &prefix, bool last) {
    std::cout << prefix << (last ? "└── " : "├── ") << label(n) << '\n';
    std::vector<const AstNode *> c;
    if (n.left)
        c.push_back(n.left.get());
    if (n.right)
        c.push_back(n.right.get());
    for (auto &a : n.arguments)
        c.push_back(a.get());
    for (std::size_t i = 0; i < c.size(); ++i)
        printAstTree(*c[i], prefix + (last ? "    " : "│   "), i + 1 == c.size());
}
