#include "rational.hpp"
#include <limits>
#include <numeric>
#include <stdexcept>

namespace {
std::int64_t addChecked(std::int64_t a, std::int64_t b) {
    std::int64_t r;
    if (__builtin_add_overflow(a, b, &r))
        throw std::overflow_error("Rational addition overflow");
    return r;
}
std::int64_t mulChecked(std::int64_t a, std::int64_t b) {
    std::int64_t r;
    if (__builtin_mul_overflow(a, b, &r))
        throw std::overflow_error("Rational multiplication overflow");
    return r;
}
std::int64_t negChecked(std::int64_t v) {
    if (v == std::numeric_limits<std::int64_t>::min())
        throw std::overflow_error("Rational negation overflow");
    return -v;
}
}
Rational::Rational() : numerator_(0), denominator_(1) {}
Rational::Rational(std::int64_t integer) : numerator_(integer), denominator_(1) {}
Rational::Rational(std::int64_t n, std::int64_t d) : numerator_(n), denominator_(d) {
    normalize();
}
Rational Rational::fromDecimal(const std::string &text) {
    const auto epos = text.find_first_of("eE");
    if (epos != std::string::npos) {
        throw std::invalid_argument("Scientific notation is approximate in Phase 5");
    }
    const auto dot = text.find('.');
    if (dot == std::string::npos)
        return Rational(std::stoll(text));
    std::string digits = text.substr(0, dot) + text.substr(dot + 1);
    if (digits.empty())
        return Rational(0);
    std::int64_t den = 1;
    for (std::size_t i = dot + 1; i < text.size(); ++i)
        den = mulChecked(den, 10);
    return Rational(std::stoll(digits), den);
}
std::int64_t Rational::numerator() const {
    return numerator_;
}
std::int64_t Rational::denominator() const {
    return denominator_;
}
bool Rational::isZero() const {
    return numerator_ == 0;
}
bool Rational::isOne() const {
    return numerator_ == 1 && denominator_ == 1;
}
bool Rational::isInteger() const {
    return denominator_ == 1;
}
double Rational::toDouble() const {
    return static_cast<double>(numerator_) / denominator_;
}
std::string Rational::toString() const {
    return denominator_ == 1 ? std::to_string(numerator_)
                             : std::to_string(numerator_) + "/" + std::to_string(denominator_);
}
Rational Rational::pow(unsigned exponent) const {
    Rational base = *this, result(1);
    while (exponent) {
        if (exponent & 1U)
            result *= base;
        exponent >>= 1U;
        if (exponent)
            base *= base;
    }
    return result;
}
Rational Rational::operator+() const {
    return *this;
}
Rational Rational::operator-() const {
    return Rational(negChecked(numerator_), denominator_);
}
Rational &Rational::operator+=(const Rational &o) {
    const auto g = std::gcd(denominator_, o.denominator_);
    const auto lm = o.denominator_ / g;
    const auto rm = denominator_ / g;
    numerator_ = addChecked(mulChecked(numerator_, lm), mulChecked(o.numerator_, rm));
    denominator_ = mulChecked(denominator_, lm);
    normalize();
    return *this;
}
Rational &Rational::operator-=(const Rational &o) {
    return *this += -o;
}
Rational &Rational::operator*=(const Rational &o) {
    const auto g1 = std::gcd(numerator_, o.denominator_);
    const auto g2 = std::gcd(o.numerator_, denominator_);
    numerator_ = mulChecked(numerator_ / g1, o.numerator_ / g2);
    denominator_ = mulChecked(denominator_ / g2, o.denominator_ / g1);
    normalize();
    return *this;
}
Rational &Rational::operator/=(const Rational &o) {
    if (o.isZero())
        throw std::domain_error("Rational division by zero");
    return *this *= Rational(o.denominator_, o.numerator_);
}
void Rational::normalize() {
    if (denominator_ == 0)
        throw std::domain_error("Rational denominator must not be zero");
    if (numerator_ == 0) {
        denominator_ = 1;
        return;
    }
    if (denominator_ < 0) {
        numerator_ = negChecked(numerator_);
        denominator_ = negChecked(denominator_);
    }
    const auto g = std::gcd(numerator_, denominator_);
    numerator_ /= g;
    denominator_ /= g;
}
Rational operator+(Rational a, const Rational &b) {
    return a += b;
}
Rational operator-(Rational a, const Rational &b) {
    return a -= b;
}
Rational operator*(Rational a, const Rational &b) {
    return a *= b;
}
Rational operator/(Rational a, const Rational &b) {
    return a /= b;
}
bool operator==(const Rational &a, const Rational &b) {
    return a.numerator() == b.numerator() && a.denominator() == b.denominator();
}
bool operator!=(const Rational &a, const Rational &b) {
    return !(a == b);
}
bool operator<(const Rational &a, const Rational &b) {
    const bool negativeA = a.numerator() < 0, negativeB = b.numerator() < 0;
    if (negativeA != negativeB)
        return negativeA;
    auto magnitude = [](std::int64_t value) -> std::uint64_t {
        // Unsigned subtraction also handles INT64_MIN without signed overflow.
        return value < 0 ? 0ULL - static_cast<std::uint64_t>(value)
                         : static_cast<std::uint64_t>(value);
    };
    std::uint64_t an = magnitude(a.numerator()), ad = a.denominator();
    std::uint64_t bn = magnitude(b.numerator()), bd = b.denominator();
    bool reverse = negativeA;
    // Compare continued fractions: inversion reverses the ordering on each step.
    // No cross multiplication, floating point rounding, or 128-bit type is needed.
    for (;;) {
        const auto aq = an / ad, bq = bn / bd;
        if (aq != bq)
            return reverse ? aq > bq : aq < bq;
        const auto ar = an % ad, br = bn % bd;
        if (!ar || !br) {
            if (ar == br)
                return false;
            return reverse ? br == 0 : ar == 0;
        }
        an = ad;
        ad = ar;
        bn = bd;
        bd = br;
        reverse = !reverse;
    }
}
bool operator<=(const Rational &a, const Rational &b) {
    return a < b || a == b;
}
bool operator>(const Rational &a, const Rational &b) {
    return b < a;
}
bool operator>=(const Rational &a, const Rational &b) {
    return b <= a;
}
