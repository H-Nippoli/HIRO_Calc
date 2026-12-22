#pragma once
#include "../array/array_math.hpp"
#include <vector>

namespace dentaku::transforms {
bool handles(const std::string &name);
bool continuous(const std::string &name);
// nullptr requests the Giac fallback for Laplace only. Invalid input throws.
std::unique_ptr<AstNode> evaluate(const AstNode &node, const array::ScalarEvaluator &scalar,
                                  std::vector<std::string> &conditions);
}
