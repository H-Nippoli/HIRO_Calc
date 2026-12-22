#pragma once

#include "ast.hpp"
#include "evaluator.hpp"

#include <complex>
#include <string>

using ComplexVariableMap = std::unordered_map<std::string, std::complex<double>>;

std::complex<double> evaluateComplexAst(const AstNode &node,
                                        const ComplexVariableMap &variables = {},
                                        AngleMode angleMode = AngleMode::Degrees);

std::string formatComplex(const std::complex<double> &value, int precision = 15);
