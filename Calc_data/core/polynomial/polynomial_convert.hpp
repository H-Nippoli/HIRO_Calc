#pragma once
#include "../ast.hpp"
#include "polynomial.hpp"
#include <memory>
#include <optional>
std::optional<Polynomial> astToPolynomial(const AstNode &node, const std::string &variable);
std::unique_ptr<AstNode> polynomialToAst(const Polynomial &polynomial);
