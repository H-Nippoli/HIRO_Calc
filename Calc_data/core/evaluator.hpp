#pragma once

#include <string>
#include <unordered_map>

#include "ast.hpp"

using VariableMap = std::unordered_map<std::string, double>;

enum class AngleMode { Degrees, Radians };

double evaluateAst(const AstNode &node, const VariableMap &variables = {},
                   AngleMode angleMode = AngleMode::Degrees);