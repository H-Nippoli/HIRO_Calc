#pragma once
#include "../ast.hpp"
#include <functional>

namespace dentaku::array {
using ScalarEvaluator = std::function<std::unique_ptr<AstNode>(const AstNode &)>;
bool isArray(const AstNode &node);
std::unique_ptr<AstNode> evaluate(const AstNode &node, const ScalarEvaluator &scalar);
std::unique_ptr<AstNode> binary(const std::string &operation, const AstNode &left,
                                const AstNode &right, const ScalarEvaluator &scalar);
std::unique_ptr<AstNode> negate(const AstNode &node, const ScalarEvaluator &scalar);
} // namespace dentaku::array
