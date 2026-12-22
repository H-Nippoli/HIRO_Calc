#pragma once
#include "rational.hpp"
#include <string>

enum class NumberKind { ExactRational, ApproximateReal, DecimalLiteral };
class NumericValue {
  public:
    NumericValue();
    explicit NumericValue(const Rational &value);
    static NumericValue approximate(double value);
    // Preserve input/verified decimal digits without a binary64 round trip.
    static NumericValue decimal(std::string value);
    NumberKind kind() const;
    bool isExact() const;
    const Rational &rational() const;
    double toDouble() const;
    std::string toString() const;

  private:
    NumberKind kind_;
    Rational rational_;
    double approximate_;
    std::string decimal_;
};
