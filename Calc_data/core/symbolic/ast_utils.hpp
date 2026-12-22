#pragma once

#include <memory>

#include "../ast.hpp"

std::unique_ptr<AstNode> cloneAst(const AstNode &node);

bool astEquals(const AstNode &left, const AstNode &right);