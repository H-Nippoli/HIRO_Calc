#pragma once
#include "../array/array_math.hpp"
namespace dentaku::scientific {
bool handles(const std::string &name);
std::unique_ptr<AstNode> evaluate(const AstNode &node, const array::ScalarEvaluator &scalar);
// nullptr means the system is not linear with exact rational coefficients.
std::unique_ptr<AstNode> linearSystem(const AstNode &equations, const AstNode &variables);
}
