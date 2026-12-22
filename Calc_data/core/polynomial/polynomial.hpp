#pragma once
#include "../number/rational.hpp"
#include <map>
#include <string>
#include <utility>

class Polynomial {
  public:
    explicit Polynomial(std::string variable = "x");
    static Polynomial constant(const Rational &value, const std::string &variable = "x");
    static Polynomial monomial(const Rational &coefficient, int degree,
                               const std::string &variable = "x");
    const std::string &variable() const;
    const std::map<int, Rational, std::greater<int>> &terms() const;
    Rational coefficient(int degree) const;
    Rational leadingCoefficient() const;
    int degree() const;
    bool isZero() const;
    bool isConstant() const;
    Rational evaluate(const Rational &x) const;
    Polynomial derivative() const;
    Polynomial pow(unsigned exponent) const;
    Polynomial scaled(const Rational &factor) const;
    Polynomial monic() const;
    std::pair<Polynomial, Polynomial> divide(const Polynomial &divisor) const;
    Polynomial gcd(const Polynomial &other) const;
    Polynomial &operator+=(const Polynomial &other);
    Polynomial &operator-=(const Polynomial &other);
    Polynomial &operator*=(const Polynomial &other);

  private:
    std::string variable_;
    std::map<int, Rational, std::greater<int>> terms_;
    void addTerm(int degree, const Rational &coefficient);
    void requireSameVariable(const Polynomial &other) const;
};
Polynomial operator+(Polynomial left, const Polynomial &right);
Polynomial operator-(Polynomial left, const Polynomial &right);
Polynomial operator*(Polynomial left, const Polynomial &right);
