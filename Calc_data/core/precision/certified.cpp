#include "certified.hpp"
#ifdef ARDUINO
#include <tommath.h>
#else
#include "../../third_party/libtommath/tommath.h"
#endif
#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace dentaku::precision {
namespace {
constexpr int places = 96;
void check(mp_err code) {
    if (code != MP_OKAY)
        throw std::runtime_error("Certified arithmetic allocation/operation failed");
}
struct Integer {
    mp_int n;
    Integer() {
        check(mp_init(&n));
    }
    explicit Integer(std::int64_t v) : Integer() {
        mp_set_i64(&n, v);
    }
    explicit Integer(const std::string &v) : Integer() {
        check(mp_read_radix(&n, v.c_str(), 10));
    }
    Integer(const Integer &v) : Integer() {
        check(mp_copy(&v.n, &n));
    }
    Integer(Integer &&v) : Integer() {
        mp_exch(&v.n, &n);
    }
    ~Integer() {
        mp_clear(&n);
    }
    Integer &operator=(Integer v) {
        mp_exch(&v.n, &n);
        return *this;
    }
    std::string str() const {
        std::size_t size = 0;
        check(mp_radix_size(&n, 10, &size));
        std::string s(size, '\0');
        check(mp_to_radix(&n, s.data(), size, nullptr, 10));
        s.resize(s.find('\0'));
        return s;
    }
};
int cmp(const Integer &a, const Integer &b) {
    return mp_cmp(&a.n, &b.n);
}
Integer operator+(const Integer &a, const Integer &b) {
    Integer r;
    check(mp_add(&a.n, &b.n, &r.n));
    return r;
}
Integer operator-(const Integer &a, const Integer &b) {
    Integer r;
    check(mp_sub(&a.n, &b.n, &r.n));
    return r;
}
Integer operator-(const Integer &a) {
    Integer r;
    check(mp_neg(&a.n, &r.n));
    return r;
}
Integer operator*(const Integer &a, const Integer &b) {
    Integer r;
    check(mp_mul(&a.n, &b.n, &r.n));
    if (mp_count_bits(&r.n) > 2048)
        throw std::length_error("Certified magnitude limit");
    return r;
}
Integer magnitude(const Integer &a) {
    Integer r;
    check(mp_abs(&a.n, &r.n));
    return r;
}
Integer tenPower(int n) {
    if (n < 0 || n > 256)
        throw std::length_error("Certified exponent limit");
    Integer r(1);
    for (int i = 0; i < n; ++i)
        check(mp_mul_d(&r.n, 10, &r.n));
    return r;
}
Integer divide(const Integer &a, const Integer &b, bool upper) {
    if (mp_iszero(&b.n))
        throw std::runtime_error("Certified division by zero");
    Integer q, r;
    check(mp_div(&a.n, &b.n, &q.n, &r.n));
    if (!mp_iszero(&r.n)) {
        bool negative = a.n.sign != b.n.sign;
        if (upper && !negative)
            q = q + Integer(1);
        if (!upper && negative)
            q = q - Integer(1);
    }
    return q;
}
const Integer &scale() {
    static const Integer s = tenPower(places);
    return s;
}
struct Interval {
    Integer lo, hi;
};
Interval whole(std::int64_t n) {
    auto v = scale() * Integer(n);
    return {v, v};
}
Interval exact(const Integer &n) {
    return {n, n};
}
Interval operator+(const Interval &a, const Interval &b) {
    return {a.lo + b.lo, a.hi + b.hi};
}
Interval operator-(const Interval &a) {
    return {-a.hi, -a.lo};
}
Interval operator-(const Interval &a, const Interval &b) {
    return a + -b;
}
Interval operator*(const Interval &a, const Interval &b) {
    std::array<Integer, 4> v = {a.lo * b.lo, a.lo * b.hi, a.hi * b.lo, a.hi * b.hi};
    auto ends = std::minmax_element(
        v.begin(), v.end(), [](const Integer &x, const Integer &y) { return cmp(x, y) < 0; });
    return {divide(*ends.first, scale(), false), divide(*ends.second, scale(), true)};
}
Interval operator/(const Interval &a, const Interval &b) {
    if (cmp(b.lo, Integer(0)) <= 0 && cmp(b.hi, Integer(0)) >= 0)
        throw std::runtime_error("Certified divisor interval contains zero");
    std::array<Integer, 4> lows = {
        divide(a.lo * scale(), b.lo, false), divide(a.lo * scale(), b.hi, false),
        divide(a.hi * scale(), b.lo, false), divide(a.hi * scale(), b.hi, false)};
    std::array<Integer, 4> highs = {
        divide(a.lo * scale(), b.lo, true), divide(a.lo * scale(), b.hi, true),
        divide(a.hi * scale(), b.lo, true), divide(a.hi * scale(), b.hi, true)};
    auto less = [](const Integer &x, const Integer &y) { return cmp(x, y) < 0; };
    return {*std::min_element(lows.begin(), lows.end(), less),
            *std::max_element(highs.begin(), highs.end(), less)};
}
Integer maxAbs(const Interval &a) {
    return cmp(magnitude(a.lo), magnitude(a.hi)) > 0 ? magnitude(a.lo) : magnitude(a.hi);
}
Interval widen(Interval a, const Integer &error) {
    a.lo = a.lo - error;
    a.hi = a.hi + error;
    return a;
}
Interval decimal(std::string value) {
    int exponent = 0;
    auto e = value.find_first_of("eE");
    if (e != std::string::npos) {
        auto text = value.substr(e + 1);
        if (text.size() > 4)
            throw std::length_error("Certified exponent limit");
        exponent = std::stoi(text);
        value.resize(e);
    }
    auto dot = value.find('.');
    if (dot != std::string::npos) {
        exponent -= int(value.size() - dot - 1);
        value.erase(dot, 1);
    }
    if (value.size() > 384)
        throw std::length_error("Certified literal limit");
    Integer n(value);
    int shift = places + exponent;
    if (shift >= 0)
        return exact(n * tenPower(shift));
    auto denominator = tenPower(-shift);
    return {divide(n, denominator, false), divide(n, denominator, true)};
}
Interval sqrtInterval(const Interval &x) {
    if (cmp(x.lo, Integer(0)) < 0)
        throw std::runtime_error("Certified sqrt requires a nonnegative interval");
    Integer lo, hi;
    auto a = x.lo * scale(), b = x.hi * scale();
    check(mp_sqrt(&a.n, &lo.n));
    check(mp_sqrt(&b.n, &hi.n));
    if (cmp(hi * hi, b) < 0)
        hi = hi + Integer(1);
    return {lo, hi};
}
Interval power(Interval a, int n) {
    if (n < -256 || n > 256)
        throw std::length_error("Certified integer power limit (256)");
    if (n < 0) {
        a = whole(1) / a;
        n = -n;
    }
    auto result = whole(1);
    while (n) {
        if (n & 1)
            result = result * a;
        n >>= 1;
        if (n)
            a = a * a;
    }
    return result;
}
// For 0<=z<=1/2, log((1+z)/(1-z))=2 sum z^(2k+1)/(2k+1).
// Remaining geometric majorant is <3 times the next term.
Interval logSeries(const Interval &z) {
    auto z2 = z * z, term = z, sum = z;
    for (int k = 1; k < 512; ++k) {
        term = term * z2;
        auto next = term / whole(2 * k + 1);
        if (cmp(maxAbs(next), Integer(1)) <= 0)
            return widen(sum * whole(2), Integer(3));
        sum = sum + next;
    }
    throw std::runtime_error("Certified log series did not converge");
}
const Interval &lnTwo() {
    static const Interval v = logSeries(whole(1) / whole(3));
    return v;
}
Interval lnEndpoint(const Integer &value) {
    if (cmp(value, scale()) == 0)
        return whole(0);
    if (cmp(value, Integer(0)) <= 0)
        throw std::runtime_error("Certified ln requires positive values");
    Interval x = exact(value);
    int k = 0;
    while (cmp(x.lo, scale()) < 0) {
        x = x * whole(2);
        if (--k < -256)
            throw std::length_error("Certified ln range");
    }
    while (cmp(x.hi, scale() * Integer(2)) > 0) {
        x = x / whole(2);
        if (++k > 256)
            throw std::length_error("Certified ln range");
    }
    return logSeries((x - whole(1)) / (x + whole(1))) + lnTwo() * whole(k);
}
Interval logarithm(const Interval &x) {
    auto l = lnEndpoint(x.lo), h = lnEndpoint(x.hi);
    return {l.lo, h.hi};
}
Interval expEndpoint(const Integer &value) {
    if (mp_iszero(&value.n))
        return whole(1);
    bool negative = cmp(value, Integer(0)) < 0;
    auto x = exact(magnitude(value));
    if (cmp(x.hi, scale() * Integer(100)) > 0)
        throw std::length_error("Certified exp range (-100..100)");
    int squarings = 0;
    while (cmp(x.hi, divide(scale(), Integer(2), true)) > 0) {
        x = x / whole(2);
        ++squarings;
    }
    auto sum = whole(1), term = whole(1);
    for (int k = 1; k < 256; ++k) {
        term = term * x / whole(k);
        sum = sum + term;
        auto next = term * x / whole(k + 1);
        if (cmp(maxAbs(next), Integer(1)) <= 0) {
            sum.hi = sum.hi + Integer(2);
            for (int i = 0; i < squarings; ++i)
                sum = sum * sum;
            return negative ? whole(1) / sum : sum;
        }
    }
    throw std::runtime_error("Certified exp series did not converge");
}
Interval exponential(const Interval &x) {
    auto l = expEndpoint(x.lo), h = expEndpoint(x.hi);
    return {l.lo, h.hi};
}
// atan Taylor remainder <= absolute value of the first omitted term for |x|<=1/2.
Interval atanSeries(const Interval &x) {
    if (mp_iszero(&x.lo.n) && mp_iszero(&x.hi.n))
        return whole(0);
    auto negativeSquare = -(x * x), term = x, sum = x;
    for (int k = 1; k < 512; ++k) {
        term = term * negativeSquare;
        auto next = term / whole(2 * k + 1);
        if (cmp(maxAbs(next), Integer(1)) <= 0)
            return widen(sum, Integer(1));
        sum = sum + next;
    }
    throw std::runtime_error("Certified atan series did not converge");
}
const Interval &piValue() {
    static const Interval v =
        atanSeries(whole(1) / whole(5)) * whole(16) - atanSeries(whole(1) / whole(239)) * whole(4);
    return v;
}
Interval arctangent(Interval x) {
    int k = 0;
    while (cmp(maxAbs(x) * Integer(2), scale()) > 0) {
        x = x / (whole(1) + sqrtInterval(whole(1) + x * x));
        if (++k > 16)
            throw std::length_error("Certified atan range");
    }
    return atanSeries(x) * whole(1L << k);
}
Interval trig(Interval x, bool cosine) {
    if (mp_iszero(&x.lo.n) && mp_iszero(&x.hi.n))
        return whole(cosine ? 1 : 0);
    if (cmp(maxAbs(x), scale() * Integer(100)) > 0)
        throw std::length_error("Certified trigonometric range (-100..100)");
    // This estimate chooses a range reduction only. All values still use intervals.
    long turns = std::lround(std::stod(x.lo.str()) / 1e96 / 6.283185307179586);
    x = x - piValue() * whole(2 * turns);
    if (cmp(maxAbs(x), scale() * Integer(4)) > 0)
        throw std::runtime_error("Certified range reduction failed");
    auto negativeSquare = -(x * x), term = cosine ? whole(1) : x, sum = term;
    for (int k = 1; k < 256; ++k) {
        int n = 2 * k + (cosine ? 0 : 1);
        term = term * negativeSquare / whole(n * (n - 1));
        // Lagrange remainder after degree n-2 is bounded by |x|^(n)/(n!).
        if (cmp(maxAbs(term), Integer(1)) <= 0)
            return widen(sum, Integer(1));
        sum = sum + term;
    }
    throw std::runtime_error("Certified trig series did not converge");
}
Interval scalar(const AstNode &node, int depth = 0) {
    if (depth > 64)
        throw std::length_error("Certified depth limit");
    if (node.type == NodeType::Number) {
        if (node.numberValue.kind() == NumberKind::ApproximateReal)
            throw std::runtime_error("Certified mode rejects binary64 input; enter decimal text");
        if (node.numberValue.isExact()) {
            auto &r = node.numberValue.rational();
            return whole(r.numerator()) / whole(r.denominator());
        }
        return decimal(node.numberValue.toString());
    }
    if (node.type == NodeType::Variable) {
        if (node.text == "pi")
            return piValue();
        if (node.text == "e")
            return exponential(whole(1));
        throw std::runtime_error("Certified mode requires real numeric input");
    }
    if (node.type == NodeType::UnaryOperation) {
        auto a = scalar(*node.left, depth + 1);
        if (node.text == "-")
            return -a;
        if (node.text == "+")
            return a;
    }
    if (node.type == NodeType::BinaryOperation) {
        auto a = scalar(*node.left, depth + 1), b = scalar(*node.right, depth + 1);
        if (node.text == "+")
            return a + b;
        if (node.text == "-")
            return a - b;
        if (node.text == "*")
            return a * b;
        if (node.text == "/")
            return a / b;
        if (node.text == "^") {
            auto n = divide(b.lo, scale(), false);
            if (cmp(b.lo, b.hi) != 0 || cmp(n * scale(), b.lo) != 0)
                throw std::runtime_error("Certified power requires an integer exponent");
            if (cmp(magnitude(n), Integer(256)) > 0)
                throw std::length_error("Certified power limit");
            return power(a, std::stoi(n.str()));
        }
    }
    if (node.type == NodeType::FunctionCall && node.text == "mod") {
        if (node.arguments.size() != 2)
            throw std::invalid_argument("mod expects exactly two arguments");
        auto a = scalar(*node.arguments[0], depth + 1);
        auto modulus = scalar(*node.arguments[1], depth + 1);
        const Integer zero(0);
        if (cmp(modulus.lo, zero) <= 0 && cmp(modulus.hi, zero) >= 0)
            throw std::runtime_error("Certified mod divisor interval contains zero");
        if (cmp(modulus.hi, zero) < 0)
            modulus = -modulus;
        const auto quotient = a / modulus;
        const auto qlo = divide(quotient.lo, scale(), false);
        const auto qhi = divide(quotient.hi, scale(), false);
        if (cmp(qlo, qhi) != 0)
            throw std::runtime_error("Certified mod quotient crosses an integer boundary");
        const auto qscaled = qlo * scale();
        const Interval integerQuotient{qscaled, qscaled};
        return a - modulus * integerQuotient;
    }
    if (node.type == NodeType::FunctionCall && node.arguments.size() == 1) {
        auto a = scalar(*node.arguments[0], depth + 1);
        if (node.text == "sqrt")
            return sqrtInterval(a);
        if (node.text == "exp")
            return exponential(a);
        if (node.text == "ln")
            return logarithm(a);
        if (node.text == "log")
            return logarithm(a) / logarithm(whole(10));
        if (node.text == "sin")
            return trig(a, false);
        if (node.text == "cos")
            return trig(a, true);
        if (node.text == "tan")
            return trig(a, false) / trig(a, true);
        if (node.text == "atan")
            return arctangent(a);
        if (node.text == "approx")
            return a;
        if (node.text == "abs") {
            if (cmp(a.lo, Integer(0)) >= 0)
                return a;
            if (cmp(a.hi, Integer(0)) <= 0)
                return -a;
            return {Integer(0), maxAbs(a)};
        }
    }
    throw std::runtime_error("Unsupported expression in certified decimal mode");
}
std::string rounded(const Integer &value, int digits) {
    bool negative = value.n.sign == MP_NEG;
    auto text = magnitude(value).str();
    if (text == "0")
        return "0";
    int exponent = int(text.size()) - places - 1;
    Integer significant;
    int removed = int(text.size()) - digits;
    if (removed > 0) {
        auto unit = tenPower(removed);
        significant = divide(magnitude(value) + divide(unit, Integer(2), false), unit, false);
    } else
        significant = magnitude(value) * tenPower(-removed);
    auto s = significant.str();
    if (int(s.size()) > digits) {
        s.resize(digits);
        ++exponent;
    }
    std::string out = (negative ? "-" : "") + s.substr(0, 1) + "." + s.substr(1);
    if (exponent)
        out += "e" + std::to_string(exponent);
    return out;
}
}
std::pair<std::string, std::string> boundsForVerification(const AstNode &input) {
    auto bounds = scalar(input);
    return {bounds.lo.str() + "e-" + std::to_string(places),
            bounds.hi.str() + "e-" + std::to_string(places)};
}
std::unique_ptr<AstNode> evaluate(const AstNode &input, unsigned digits) {
    if (digits != 32 && digits != 48)
        throw std::invalid_argument("Certified digits must be 32 or 48");
    if (input.type == NodeType::FunctionCall && input.text == "array") {
        std::vector<std::unique_ptr<AstNode>> args;
        for (const auto &arg : input.arguments)
            args.push_back(evaluate(*arg, digits));
        return AstNode::makeFunction("array", std::move(args));
    }
    auto bounds = scalar(input);
    auto lo = rounded(bounds.lo, digits), hi = rounded(bounds.hi, digits);
    if (lo != hi)
        throw std::runtime_error(
            std::to_string(digits) +
            " significant digits cannot be certified (cancellation, range or rounding boundary)");
    return AstNode::makeDecimal(lo);
}
}
