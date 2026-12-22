#pragma once
#include <cstdint>
#include <string>

class Rational {
  public:
    Rational();
    explicit Rational(std::int64_t integer);
    Rational(std::int64_t numerator, std::int64_t denominator);
    static Rational fromDecimal(const std::string &text);
    std::int64_t numerator() const;
    std::int64_t denominator() const;
    bool isZero() const;
    bool isOne() const;
    bool isInteger() const;
    double toDouble() const;
    std::string toString() const;
    Rational pow(unsigned exponent) const;
    Rational operator+() const;
    Rational operator-() const;
    Rational &operator+=(const Rational &other);
    Rational &operator-=(const Rational &other);
    Rational &operator*=(const Rational &other);
    Rational &operator/=(const Rational &other);

  private:
    std::int64_t numerator_;
    std::int64_t denominator_;
    void normalize();
};
Rational operator+(Rational left, const Rational &right);
Rational operator-(Rational left, const Rational &right);
Rational operator*(Rational left, const Rational &right);
Rational operator/(Rational left, const Rational &right);
bool operator==(const Rational &left, const Rational &right);
bool operator!=(const Rational &left, const Rational &right);
bool operator<(const Rational &left, const Rational &right);
bool operator<=(const Rational &left, const Rational &right);
bool operator>(const Rational &left, const Rational &right);
bool operator>=(const Rational &left, const Rational &right);
