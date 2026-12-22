#pragma once

#include "core/ast.hpp"

#include <string>
#include <string_view>

std::string latexToInternal(std::string_view input);
std::string astToLatex(const AstNode &node);
