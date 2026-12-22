#pragma once

#include "../ast.hpp"

#include <memory>

std::unique_ptr<AstNode> canonicalize(std::unique_ptr<AstNode> node);
