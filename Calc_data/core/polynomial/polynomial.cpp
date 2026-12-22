#include "polynomial.hpp"
#include <stdexcept>
#include <utility>
Polynomial::Polynomial(std::string v) : variable_(std::move(v)) {}
Polynomial Polynomial::constant(const Rational &c, const std::string &v) {
    Polynomial p(v);
    p.addTerm(0, c);
    return p;
}
Polynomial Polynomial::monomial(const Rational &c, int d, const std::string &v) {
    if (d < 0)
        throw std::invalid_argument("Negative polynomial degree");
    Polynomial p(v);
    p.addTerm(d, c);
    return p;
}
const std::string &Polynomial::variable() const {
    return variable_;
}
const std::map<int, Rational, std::greater<int>> &Polynomial::terms() const {
    return terms_;
}
Rational Polynomial::coefficient(int d) const {
    auto i = terms_.find(d);
    return i == terms_.end() ? Rational(0) : i->second;
}
Rational Polynomial::leadingCoefficient() const {
    return isZero() ? Rational(0) : terms_.begin()->second;
}
int Polynomial::degree() const {
    return isZero() ? -1 : terms_.begin()->first;
}
bool Polynomial::isZero() const {
    return terms_.empty();
}
bool Polynomial::isConstant() const {
    return degree() <= 0;
}
void Polynomial::addTerm(int d, const Rational &c) {
    if (c.isZero())
        return;
    auto i = terms_.find(d);
    if (i == terms_.end())
        terms_.emplace(d, c);
    else {
        i->second += c;
        if (i->second.isZero())
            terms_.erase(i);
    }
}
void Polynomial::requireSameVariable(const Polynomial &o) const {
    if (variable_ != o.variable_)
        throw std::invalid_argument("Polynomial variable mismatch");
}
Rational Polynomial::evaluate(const Rational &x) const {
    Rational r(0);
    for (auto &[d, c] : terms_)
        r += c * x.pow(static_cast<unsigned>(d));
    return r;
}
Polynomial &Polynomial::operator+=(const Polynomial &o) {
    requireSameVariable(o);
    for (auto &[d, c] : o.terms_)
        addTerm(d, c);
    return *this;
}
Polynomial &Polynomial::operator-=(const Polynomial &o) {
    requireSameVariable(o);
    for (auto &[d, c] : o.terms_)
        addTerm(d, -c);
    return *this;
}
Polynomial &Polynomial::operator*=(const Polynomial &o) {
    requireSameVariable(o);
    Polynomial r(variable_);
    for (auto &[a, ca] : terms_)
        for (auto &[b, cb] : o.terms_)
            r.addTerm(a + b, ca * cb);
    *this = std::move(r);
    return *this;
}
Polynomial Polynomial::scaled(const Rational &f) const {
    Polynomial r(variable_);
    for (auto &[d, c] : terms_)
        r.addTerm(d, c * f);
    return r;
}
Polynomial Polynomial::monic() const {
    if (isZero())
        return *this;
    return scaled(Rational(1) / leadingCoefficient());
}
Polynomial Polynomial::pow(unsigned e) const {
    Polynomial base = *this, r = constant(Rational(1), variable_);
    while (e) {
        if (e & 1U)
            r *= base;
        e >>= 1U;
        if (e)
            base *= base;
    }
    return r;
}
Polynomial Polynomial::derivative() const {
    Polynomial r(variable_);
    for (auto &[d, c] : terms_)
        if (d > 0)
            r.addTerm(d - 1, c * Rational(d));
    return r;
}
std::pair<Polynomial, Polynomial> Polynomial::divide(const Polynomial &divisor) const {
    requireSameVariable(divisor);
    if (divisor.isZero())
        throw std::domain_error("Polynomial division by zero");
    Polynomial q(variable_), r = *this;
    std::size_t guard = 0;
    while (!r.isZero() && r.degree() >= divisor.degree()) {
        if (++guard > 4096)
            throw std::runtime_error("Polynomial division did not converge");
        int d = r.degree() - divisor.degree();
        Rational c = r.leadingCoefficient() / divisor.leadingCoefficient();
        Polynomial t = monomial(c, d, variable_);
        q += t;
        r -= t * divisor;
    }
    return {q, r};
}
Polynomial Polynomial::gcd(const Polynomial &other) const {
    requireSameVariable(other);
    Polynomial a = *this, b = other;
    std::size_t guard = 0;
    while (!b.isZero()) {
        if (++guard > 4096)
            throw std::runtime_error("Polynomial GCD did not converge");
        auto qr = a.divide(b);
        a = std::move(b);
        b = std::move(qr.second);
    }
    return a.isZero() ? a : a.monic();
}
Polynomial operator+(Polynomial a, const Polynomial &b) {
    return a += b;
}
Polynomial operator-(Polynomial a, const Polynomial &b) {
    return a -= b;
}
Polynomial operator*(Polynomial a, const Polynomial &b) {
    return a *= b;
}
