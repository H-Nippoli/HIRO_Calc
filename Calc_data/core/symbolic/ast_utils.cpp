#include "ast_utils.hpp"
std::unique_ptr<AstNode> cloneAst(const AstNode &n) {
    switch (n.type) {
    case NodeType::Number:
        if (n.numberValue.kind() == NumberKind::DecimalLiteral)
            return AstNode::makeDecimal(n.numberValue.toString());
        return n.numberValue.isExact() ? AstNode::makeRational(n.numberValue.rational())
                                       : AstNode::makeApproximate(n.numberValue.toDouble());
    case NodeType::Variable:
        return AstNode::makeVariable(n.text);
    case NodeType::UnaryOperation:
        return AstNode::makeUnary(n.text, cloneAst(*n.left));
    case NodeType::BinaryOperation:
        return AstNode::makeBinary(n.text, cloneAst(*n.left), cloneAst(*n.right));
    case NodeType::FunctionCall: {
        std::vector<std::unique_ptr<AstNode>> a;
        for (auto &x : n.arguments)
            a.push_back(cloneAst(*x));
        return AstNode::makeFunction(n.text, std::move(a));
    }
    }
    return nullptr;
}
bool astEquals(const AstNode &a, const AstNode &b) {
    if (a.type != b.type)
        return false;
    switch (a.type) {
    case NodeType::Number:
        if (a.numberValue.kind() == NumberKind::DecimalLiteral ||
            b.numberValue.kind() == NumberKind::DecimalLiteral)
            return a.numberValue.kind() == b.numberValue.kind() &&
                   a.numberValue.toString() == b.numberValue.toString();
        return a.numberValue.isExact() == b.numberValue.isExact() &&
               (a.numberValue.isExact() ? a.numberValue.rational() == b.numberValue.rational()
                                        : a.numberValue.toDouble() == b.numberValue.toDouble());
    case NodeType::Variable:
        return a.text == b.text;
    case NodeType::UnaryOperation:
        return a.text == b.text && astEquals(*a.left, *b.left);
    case NodeType::BinaryOperation:
        return a.text == b.text && astEquals(*a.left, *b.left) && astEquals(*a.right, *b.right);
    case NodeType::FunctionCall:
        if (a.text != b.text || a.arguments.size() != b.arguments.size())
            return false;
        for (std::size_t i = 0; i < a.arguments.size(); ++i)
            if (!astEquals(*a.arguments[i], *b.arguments[i]))
                return false;
        return true;
    }
    return false;
}
