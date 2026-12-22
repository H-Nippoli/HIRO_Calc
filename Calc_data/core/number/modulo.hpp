#pragma once

#include "rational.hpp"
#include <cmath>
#include <cstdint>
#include <limits>
#include <stdexcept>

namespace dentaku::number {

inline double realModulo(double dividend, double divisor) {
    if (!std::isfinite(dividend) || !std::isfinite(divisor))
        throw std::invalid_argument("mod requires finite real arguments");
    const double modulus = std::abs(divisor);
    if (modulus == 0)
        throw std::domain_error("mod divisor must not be zero");
    double remainder = std::fmod(dividend, modulus);
    if (remainder < 0)
        remainder += modulus;
    if (remainder == modulus)
        remainder = std::nextafter(modulus, 0.0);
    if (remainder == 0)
        return 0.0;
    if (!std::isfinite(remainder))
        throw std::overflow_error("mod result is not finite");
    return remainder;
}

inline std::uint64_t unsignedMagnitude(std::int64_t value) {
    return value < 0 ? std::uint64_t(-(value + 1)) + 1 : std::uint64_t(value);
}

inline Rational exactModulo(const Rational &dividend, const Rational &divisor) {
    if (divisor.isZero())
        throw std::domain_error("mod divisor must not be zero");
    if (dividend.isInteger() && divisor.isInteger()) {
        const auto modulus = unsignedMagnitude(divisor.numerator());
        const auto magnitude = unsignedMagnitude(dividend.numerator());
        auto remainder = magnitude % modulus;
        if (dividend.numerator() < 0 && remainder != 0)
            remainder = modulus - remainder;
        return Rational(static_cast<std::int64_t>(remainder));
    }
    if (divisor.numerator() == std::numeric_limits<std::int64_t>::min())
        throw std::overflow_error("Exact mod divisor magnitude is outside Rational range");
    const Rational modulus(divisor.numerator() < 0 ? -divisor.numerator() : divisor.numerator(),
                           divisor.denominator());
    const Rational quotient = dividend / modulus;
    auto integerPart = quotient.numerator() / quotient.denominator();
    if (quotient.numerator() < 0 && quotient.numerator() % quotient.denominator() != 0)
        --integerPart;
    return dividend - Rational(integerPart) * modulus;
}

} // namespace dentaku::number
