#pragma once

#include "../ast.hpp"
#include <array>
#include <complex>
#include <string>
#include <vector>

namespace dentaku::units {

using Dimension = std::array<int, 8>; // kg, m, s, A, K, mol, cd, JPY

class Catalog;

struct Quantity {
    std::complex<double> value{0.0, 0.0};
    Dimension dimension{};
};

Quantity evaluate(const AstNode &node, const Catalog *catalog = nullptr);
std::string format(const Quantity &quantity, bool engineeringImaginary = false);
std::string source(const Quantity &quantity); // Round-trip history with explicit multiplication.
std::string normalizeInput(const std::string &input,
                           const std::vector<std::string> &memoryNames = {});

} // namespace dentaku::units
