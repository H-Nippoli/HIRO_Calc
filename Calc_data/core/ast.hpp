#pragma once
#include "number/numeric_value.hpp"
#include <memory>
#include <string>
#include <vector>
enum class NodeType { Number, Variable, UnaryOperation, BinaryOperation, FunctionCall };
struct AstNode {
    NodeType type = NodeType::Number;
    NumericValue numberValue;
    std::string text;
    std::unique_ptr<AstNode> left, right;
    std::vector<std::unique_ptr<AstNode>> arguments;
    static std::unique_ptr<AstNode> makeNumber(double value);
    static std::unique_ptr<AstNode> makeInteger(std::int64_t value);
    static std::unique_ptr<AstNode> makeRational(const Rational &value);
    static std::unique_ptr<AstNode> makeApproximate(double value);
    static std::unique_ptr<AstNode> makeDecimal(const std::string &value);
    static std::unique_ptr<AstNode> makeVariable(const std::string &name);
    static std::unique_ptr<AstNode> makeUnary(const std::string &op,
                                              std::unique_ptr<AstNode> operand);
    static std::unique_ptr<AstNode> makeBinary(const std::string &op, std::unique_ptr<AstNode> lhs,
                                               std::unique_ptr<AstNode> rhs);
    static std::unique_ptr<AstNode> makeFunction(const std::string &name,
                                                 std::vector<std::unique_ptr<AstNode>> args);
};
std::string astToString(const AstNode &node);
void printAstTree(const AstNode &node, const std::string &prefix = "", bool isLast = true);
