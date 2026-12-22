#pragma once
#include "../ast.hpp"
#include <utility>
// Outward integer interval arithmetic. Only returns numbers when both endpoints
// round to the same 32 or 48 significant decimal digits (round-to-nearest, ties away).
namespace dentaku::precision {
std::unique_ptr<AstNode> evaluate(const AstNode &input, unsigned digits = 32);
// Host verification checks interval containment as well as final rounding.
std::pair<std::string, std::string> boundsForVerification(const AstNode &input);
}
