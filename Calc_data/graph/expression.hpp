#pragma once
#include "core/ast.hpp"
#include "core/engine/calculator_engine.hpp"

namespace dentaku::graph {
// Resolve calculus before sampling. No CAS execution occurs per plotted point.
std::unique_ptr<AstNode> prepareGraphExpression(const AstNode &expression,
                                                CalculatorEngine &engine);
}
