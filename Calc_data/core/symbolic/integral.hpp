#pragma once

#include "../ast.hpp"

#include <memory>
#include <string>

std::unique_ptr<AstNode> integrateAst(const AstNode &expression, const std::string &variable);

std::unique_ptr<AstNode> evaluateDefiniteIntegral(const AstNode &expression,
                                                  const std::string &variable,
                                                  const AstNode &lowerBound,
                                                  const AstNode &upperBound);
