#pragma once

#include "../ast.hpp"

#include <memory>

std::unique_ptr<AstNode> simplifyRadicals(std::unique_ptr<AstNode> node);
