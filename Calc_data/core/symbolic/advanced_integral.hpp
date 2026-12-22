#pragma once

#include "../ast.hpp"

#include <memory>
#include <string>

// Exact, bounded integration by parts for P(x)*sin(a*x+b), cos and exp (degree <= 8).
// Returns null for expressions outside this rule, preserving the general CAS fallback.
std::unique_ptr<AstNode> integratePolynomialFunction(const AstNode &expression,
                                                     const std::string &variable);

std::unique_ptr<AstNode> integrateAdvanced(const AstNode &expression, const std::string &variable);

// Bounded polynomial-chain substitution for one sin/cos/exp outer function.
// Returns null when the exact polynomial multiplier is not a constant multiple
// of the inner derivative.
std::unique_ptr<AstNode> integrateSubstitution(const AstNode &expression,
                                               const std::string &variable);
