#pragma once
#include "../ast.hpp"
#include "polynomial.hpp"
#include <memory>
#include <vector>
std::vector<Rational> rationalRootsWithMultiplicity(const Polynomial &polynomial);
std::unique_ptr<AstNode> factorPolynomial(const Polynomial &polynomial);
std::unique_ptr<AstNode> solvePolynomial(const Polynomial &polynomial);

std::unique_ptr<AstNode> numericalRoots(const Polynomial &polynomial, double tolerance = 1.0e-12,
                                        std::size_t maxIterations = 2000);
