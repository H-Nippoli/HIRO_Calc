#pragma once
#include "../ast.hpp"
#include <complex>
#include <cstddef>
#include <string>
struct NumericalIntegralOptions {
    double tolerance = 1e-9;
    std::size_t maxDepth = 20;
    std::size_t maxEvaluations = 100000;
};
std::complex<double> numericalIntegral(const AstNode &, const std::string &, double, double,
                                       const NumericalIntegralOptions & = {});

enum class InfiniteBound { NegativeInfinity, Finite, PositiveInfinity };

std::complex<double> improperNumericalIntegral(const AstNode &expression,
                                               const std::string &variable, InfiniteBound lowerType,
                                               double lowerValue, InfiniteBound upperType,
                                               double upperValue,
                                               const NumericalIntegralOptions &options = {});
