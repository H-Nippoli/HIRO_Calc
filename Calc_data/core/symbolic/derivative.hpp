#pragma once

#include <memory>
#include <string>

#include "../ast.hpp"

std::unique_ptr<AstNode> differentiate(const AstNode &node, const std::string &variable);