#pragma once

#include <cstddef>
#include <memory>

#include "../ast.hpp"

std::unique_ptr<AstNode> simplifyAst(std::unique_ptr<AstNode> node);

std::unique_ptr<AstNode> simplifyFully(std::unique_ptr<AstNode> node, std::size_t maxPasses = 32);