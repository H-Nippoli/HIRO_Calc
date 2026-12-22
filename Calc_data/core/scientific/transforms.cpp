#include "transforms.hpp"
#include "../complex_evaluator.hpp"
#include "../symbolic/ast_utils.hpp"
#include "../symbolic/derivative.hpp"
#include "../symbolic/simplify.hpp"
#include <algorithm>
#include <cmath>
#include <complex>
#include <optional>
#include <stdexcept>

namespace dentaku::transforms {
namespace {
using P = std::unique_ptr<AstNode>;
using Poly = std::vector<P>;
P n(std::int64_t v) {
    return AstNode::makeInteger(v);
}
P c(const AstNode &v) {
    return cloneAst(v);
}
P v(const std::string &name) {
    return AstNode::makeVariable(name);
}
P op(const char *name, P a, P b) {
    return simplifyFully(AstNode::makeBinary(name, std::move(a), std::move(b)));
}
P neg(P a) {
    return simplifyFully(AstNode::makeUnary("-", std::move(a)));
}
P fn(const char *name, P arg) {
    std::vector<P> args;
    args.push_back(std::move(arg));
    return AstNode::makeFunction(name, std::move(args));
}
bool zero(const AstNode &a) {
    return a.type == NodeType::Number && a.numberValue.toDouble() == 0;
}
bool has(const AstNode &a, const std::string &name) {
    if (a.type == NodeType::Variable && a.text == name)
        return true;
    if (a.left && has(*a.left, name))
        return true;
    if (a.right && has(*a.right, name))
        return true;
    for (const auto &arg : a.arguments)
        if (has(*arg, name))
            return true;
    return false;
}
std::optional<int> integer(const AstNode &a, int maximum) {
    if (a.type != NodeType::Number || !a.numberValue.isExact())
        return {};
    const auto &r = a.numberValue.rational();
    if (!r.isInteger() || r.numerator() < 0 || r.numerator() > maximum)
        return {};
    return int(r.numerator());
}
std::int64_t factorial(int count) {
    std::int64_t r = 1;
    for (int k = 2; k <= count; ++k)
        r *= k;
    return r;
}
void condition(std::vector<std::string> &list, std::string text) {
    if (std::find(list.begin(), list.end(), text) == list.end())
        list.push_back(std::move(text));
}
void realPositive(const AstNode &a, std::vector<std::string> &conditions) {
    std::optional<std::complex<double>> z;
    try {
        z = evaluateComplexAst(a, {}, AngleMode::Radians);
    } catch (const std::exception &) {
    }
    if (z) {
        if (!std::isfinite(z->real()) || z->imag() != 0 || z->real() <= 0)
            throw std::invalid_argument("Transform decay/width must be positive and real");
    } else
        condition(conditions, astToString(a) + " is real and > 0");
}
// Bounded polynomial decomposition with symbolic constant coefficients.
std::optional<Poly> polynomial(const AstNode &a, const std::string &source, int maximum) {
    if (!has(a, source)) {
        Poly p;
        p.push_back(c(a));
        return p;
    }
    if (a.type == NodeType::Variable) {
        Poly p;
        p.push_back(n(0));
        p.push_back(n(1));
        return p;
    }
    if (a.type == NodeType::UnaryOperation) {
        auto p = polynomial(*a.left, source, maximum);
        if (p && a.text == "-")
            for (auto &term : *p)
                term = neg(std::move(term));
        return p;
    }
    if (a.type != NodeType::BinaryOperation)
        return {};
    auto left = polynomial(*a.left, source, maximum);
    if (!left)
        return {};
    if (a.text == "/" && !has(*a.right, source)) {
        for (auto &term : *left)
            term = op("/", std::move(term), c(*a.right));
        return left;
    }
    if (a.text == "^") {
        auto power = integer(*a.right, maximum);
        if (!power)
            return {};
        Poly result;
        result.push_back(n(1));
        for (int k = 0; k < *power; ++k) {
            if (result.size() + left->size() - 2 > std::size_t(maximum))
                return {};
            Poly next(result.size() + left->size() - 1);
            for (auto &term : next)
                term = n(0);
            for (std::size_t i = 0; i < result.size(); ++i)
                for (std::size_t j = 0; j < left->size(); ++j)
                    next[i + j] =
                        op("+", std::move(next[i + j]), op("*", c(*result[i]), c(*(*left)[j])));
            result = std::move(next);
        }
        return result;
    }
    auto right = polynomial(*a.right, source, maximum);
    if (!right)
        return {};
    Poly result;
    if (a.text == "+" || a.text == "-") {
        result.resize(std::max(left->size(), right->size()));
        for (std::size_t i = 0; i < result.size(); ++i)
            result[i] = op(a.text.c_str(), i < left->size() ? c(*(*left)[i]) : n(0),
                           i < right->size() ? c(*(*right)[i]) : n(0));
    } else if (a.text == "*") {
        if (left->size() + right->size() - 2 > std::size_t(maximum))
            return {};
        result.resize(left->size() + right->size() - 1);
        for (auto &term : result)
            term = n(0);
        for (std::size_t i = 0; i < left->size(); ++i)
            for (std::size_t j = 0; j < right->size(); ++j)
                result[i + j] =
                    op("+", std::move(result[i + j]), op("*", c(*(*left)[i]), c(*(*right)[j])));
    } else
        return {};
    while (result.size() > 1 && zero(*result.back()))
        result.pop_back();
    return result;
}
P coeff(const Poly &p, std::size_t k) {
    return k < p.size() ? c(*p[k]) : n(0);
}
P laplace(const AstNode &f, const std::string &source, const AstNode &target,
          std::vector<std::string> &conditions) {
    auto roc = [&] { condition(conditions, "Re(" + astToString(target) + ") > 0"); };
    if (auto p = polynomial(f, source, 16)) {
        P result = n(0);
        for (std::size_t k = 0; k < p->size(); ++k)
            if (!zero(*(*p)[k]))
                result = op("+", std::move(result),
                            op("/", op("*", c(*(*p)[k]), n(factorial(int(k)))),
                               op("^", c(target), n(k + 1))));
        if (!zero(*result))
            roc();
        return result;
    }
    if (f.type == NodeType::UnaryOperation) {
        auto r = laplace(*f.left, source, target, conditions);
        return r && f.text == "-" ? neg(std::move(r)) : std::move(r);
    }
    if (f.type == NodeType::BinaryOperation) {
        if (f.text == "+" || f.text == "-") {
            auto a = laplace(*f.left, source, target, conditions),
                 b = laplace(*f.right, source, target, conditions);
            if (a && b)
                return op(f.text.c_str(), std::move(a), std::move(b));
            return nullptr;
        }
        if (f.text == "*" || f.text == "/") {
            if (!has(*f.right, source)) {
                auto a = laplace(*f.left, source, target, conditions);
                if (a)
                    return op(f.text.c_str(), std::move(a), c(*f.right));
            }
            if (f.text == "*" && !has(*f.left, source)) {
                auto b = laplace(*f.right, source, target, conditions);
                if (b)
                    return op("*", c(*f.left), std::move(b));
            }
            if (f.text == "*")
                for (int side = 0; side < 2; ++side) {
                    const auto &a = side ? *f.right : *f.left;
                    const auto &b = side ? *f.left : *f.right;
                    if (a.type == NodeType::FunctionCall && a.text == "exp" &&
                        a.arguments.size() == 1) {
                        auto p = polynomial(*a.arguments[0], source, 1);
                        if (p) {
                            auto shifted = op("-", c(target), coeff(*p, 1));
                            auto r = laplace(b, source, *shifted, conditions);
                            if (r)
                                return op("*", fn("exp", coeff(*p, 0)), std::move(r));
                        }
                    }
                }
        }
    }
    if (f.type == NodeType::FunctionCall && f.arguments.size() == 1) {
        auto p = polynomial(*f.arguments[0], source, 1);
        if (!p)
            return nullptr;
        auto rate = coeff(*p, 1), offset = coeff(*p, 0);
        if (f.text == "exp") {
            auto shifted = op("-", c(target), std::move(rate));
            condition(conditions, "Re(" + astToString(*shifted) + ") > 0");
            return op("/", fn("exp", std::move(offset)), std::move(shifted));
        }
        if ((f.text == "sin" || f.text == "cos") && zero(*offset)) {
            // A complex rate changes the convergence half-plane; keep it explicit.
            condition(conditions,
                      "Re(" + astToString(target) + ") > abs(Im(" + astToString(*rate) + "))");
            auto denominator = op("+", op("^", c(target), n(2)), op("^", c(*rate), n(2)));
            return op("/", f.text == "sin" ? std::move(rate) : c(target), std::move(denominator));
        }
    }
    return nullptr;
}
P inverseLaplace(const AstNode &f, const std::string &source, const AstNode &target) {
    if (zero(f))
        return n(0);
    if (f.type == NodeType::UnaryOperation) {
        auto r = inverseLaplace(*f.left, source, target);
        return r && f.text == "-" ? neg(std::move(r)) : std::move(r);
    }
    if (f.type == NodeType::BinaryOperation && (f.text == "+" || f.text == "-")) {
        auto a = inverseLaplace(*f.left, source, target),
             b = inverseLaplace(*f.right, source, target);
        if (a && b)
            return op(f.text.c_str(), std::move(a), std::move(b));
        return nullptr;
    }
    if (f.type == NodeType::BinaryOperation && f.text == "*") {
        if (!has(*f.left, source)) {
            auto b = inverseLaplace(*f.right, source, target);
            if (b)
                return op("*", c(*f.left), std::move(b));
        }
        if (!has(*f.right, source)) {
            auto a = inverseLaplace(*f.left, source, target);
            if (a)
                return op("*", std::move(a), c(*f.right));
        }
    }
    if (f.type != NodeType::BinaryOperation || f.text != "/")
        return nullptr;
    if (!has(*f.left, source)) {
        const AstNode *base = f.right.get();
        int order = 1;
        if (base->type == NodeType::BinaryOperation && base->text == "^") {
            auto power = integer(*base->right, 16);
            if (!power || !*power)
                return nullptr;
            order = *power;
            base = base->left.get();
        }
        auto p = polynomial(*base, source, 1);
        if (p && p->size() == 2) {
            auto rate = neg(op("/", coeff(*p, 0), coeff(*p, 1)));
            return op("*",
                      op("/", c(*f.left),
                         op("*", op("^", coeff(*p, 1), n(order)), n(factorial(order - 1)))),
                      op("*", op("^", c(target), n(order - 1)),
                         fn("exp", op("*", std::move(rate), c(target)))));
        }
    }
    // Rational-coefficient quadratic response, including over/critical damping.
    auto numerator = polynomial(*f.left, source, 1), denominator = polynomial(*f.right, source, 2);
    if (!numerator || !denominator || denominator->size() != 3)
        return nullptr;
    auto q2 = coeff(*denominator, 2),
         shift = neg(op("/", coeff(*denominator, 1), op("*", n(2), c(*q2))));
    auto beta2 = op("-", op("/", coeff(*denominator, 0), c(*q2)), op("^", c(*shift), n(2)));
    std::complex<double> betaValue;
    try {
        betaValue = evaluateComplexAst(*beta2, {}, AngleMode::Radians);
    } catch (const std::exception &) {
        return nullptr;
    }
    if (!std::isfinite(betaValue.real()) || betaValue.imag() != 0)
        return nullptr;
    auto a = coeff(*numerator, 1), b = op("+", coeff(*numerator, 0), op("*", c(*a), c(*shift)));
    P response;
    if (zero(*beta2))
        response = op("+", std::move(a), op("*", std::move(b), c(target)));
    else {
        const bool oscillatory = betaValue.real() > 0;
        auto rate = fn("sqrt", oscillatory ? c(*beta2) : neg(c(*beta2)));
        auto phase = op("*", c(*rate), c(target));
        if (oscillatory)
            response = op("+", op("*", std::move(a), fn("cos", c(*phase))),
                          op("*", op("/", std::move(b), c(*rate)), fn("sin", c(*phase))));
        else {
            auto scaled = op("/", std::move(b), c(*rate));
            response =
                op("+", op("*", op("/", op("+", c(*a), c(*scaled)), n(2)), fn("exp", c(*phase))),
                   op("*", op("/", op("-", c(*a), c(*scaled)), n(2)), fn("exp", neg(c(*phase)))));
        }
    }
    return op("*", op("/", fn("exp", op("*", std::move(shift), c(target))), std::move(q2)),
              std::move(response));
}
P absCoefficient(const AstNode &f, const std::string &source) {
    if (f.type == NodeType::FunctionCall && f.text == "abs" && f.arguments.size() == 1 &&
        f.arguments[0]->type == NodeType::Variable && f.arguments[0]->text == source)
        return n(1);
    if (f.type == NodeType::UnaryOperation) {
        auto a = absCoefficient(*f.left, source);
        return a && f.text == "-" ? neg(std::move(a)) : std::move(a);
    }
    if (f.type == NodeType::BinaryOperation && f.text == "*") {
        if (!has(*f.left, source)) {
            auto b = absCoefficient(*f.right, source);
            if (b)
                return op("*", c(*f.left), std::move(b));
        }
        if (!has(*f.right, source)) {
            auto a = absCoefficient(*f.left, source);
            if (a)
                return op("*", std::move(a), c(*f.right));
        }
    }
    return nullptr;
}
P fourier(const AstNode &f, const std::string &source, const AstNode &target, bool inverse,
          std::vector<std::string> &conditions) {
    if (zero(f))
        return n(0);
    if (f.type == NodeType::UnaryOperation) {
        auto r = fourier(*f.left, source, target, inverse, conditions);
        return r && f.text == "-" ? neg(std::move(r)) : std::move(r);
    }
    if (f.type == NodeType::BinaryOperation) {
        if (f.text == "+" || f.text == "-") {
            auto a = fourier(*f.left, source, target, inverse, conditions),
                 b = fourier(*f.right, source, target, inverse, conditions);
            if (a && b)
                return op(f.text.c_str(), std::move(a), std::move(b));
            return nullptr;
        }
        if (f.text == "*" || f.text == "/") {
            if (!has(*f.right, source)) {
                auto a = fourier(*f.left, source, target, inverse, conditions);
                if (a)
                    return op(f.text.c_str(), std::move(a), c(*f.right));
            }
            if (f.text == "*" && !has(*f.left, source)) {
                auto b = fourier(*f.right, source, target, inverse, conditions);
                if (b)
                    return op("*", c(*f.left), std::move(b));
            }
        }
    }
    auto normalized = [&](P value) {
        return inverse ? op("/", std::move(value), op("*", n(2), v("pi"))) : std::move(value);
    };
    if (f.type == NodeType::FunctionCall && f.text == "exp" && f.arguments.size() == 1) {
        auto p = polynomial(*f.arguments[0], source, 2);
        if (p && p->size() == 3) {
            auto decay = neg(coeff(*p, 2));
            realPositive(*decay, conditions);
            auto linear = coeff(*p, 1);
            auto exponent = op("+", coeff(*p, 0),
                               op("/", op("-", op("^", c(*linear), n(2)), op("^", c(target), n(2))),
                                  op("*", n(4), c(*decay))));
            exponent =
                op("+", std::move(exponent),
                   op("*", v("i"),
                      op("/", op("*", n(inverse ? 1 : -1), op("*", std::move(linear), c(target))),
                         op("*", n(2), c(*decay)))));
            return normalized(op("*", fn("sqrt", op("/", v("pi"), std::move(decay))),
                                 fn("exp", std::move(exponent))));
        }
        if (auto coefficient = absCoefficient(*f.arguments[0], source)) {
            auto decay = neg(std::move(coefficient));
            realPositive(*decay, conditions);
            return normalized(op("/", op("*", n(2), c(*decay)),
                                 op("+", op("^", c(*decay), n(2)), op("^", c(target), n(2)))));
        }
    }
    if (f.type == NodeType::BinaryOperation && f.text == "/" && !has(*f.left, source)) {
        auto p = polynomial(*f.right, source, 2);
        if (p && p->size() == 3 && zero(*(*p)[1])) {
            auto width = fn("sqrt", op("/", coeff(*p, 0), coeff(*p, 2)));
            realPositive(*width, conditions);
            return normalized(
                op("*", op("/", op("*", c(*f.left), v("pi")), op("*", c(*width), coeff(*p, 2))),
                   fn("exp", neg(op("*", c(*width), fn("abs", c(target)))))));
        }
    }
    return nullptr;
}
P discrete(const AstNode &node, const array::ScalarEvaluator &scalar) {
    if (node.arguments.size() != 1)
        throw std::invalid_argument("DFT/FFT expects one sample vector");
    auto input = scalar(*node.arguments[0]);
    if (!array::isArray(*input) || input->arguments.empty() || input->arguments.size() > 64)
        throw std::invalid_argument("DFT/FFT expects 1..64 real or complex samples");
    const auto count = input->arguments.size();
    const bool fast = node.text == "fft" || node.text == "ifft";
    if (fast && (count & (count - 1)))
        throw std::invalid_argument("FFT length must be a power of two (1..64); use dft otherwise");
    const bool inverse = node.text == "ifft" || node.text == "idft";
    std::vector<std::complex<double>> values;
    values.reserve(count);
    for (const auto &sample : input->arguments) {
        auto z = evaluateComplexAst(*sample, {}, AngleMode::Radians);
        if (!std::isfinite(z.real()) || !std::isfinite(z.imag()))
            throw std::invalid_argument("Nonfinite DFT sample");
        values.push_back(z);
    }
    constexpr double pi = 3.14159265358979323846;
    auto twiddle = [&](std::size_t k, std::size_t length) {
        k %= length;
        if (!k)
            return std::complex<double>(1, 0);
        if (length % 2 == 0 && k == length / 2)
            return std::complex<double>(-1, 0);
        if (length % 4 == 0 && k == length / 4)
            return std::complex<double>(0, inverse ? 1 : -1);
        if (length % 4 == 0 && k == 3 * length / 4)
            return std::complex<double>(0, inverse ? -1 : 1);
        return std::polar(1., (inverse ? 2 : -2) * pi * double(k) / double(length));
    };
    if (fast) {
        for (std::size_t i = 1, j = 0; i < count; ++i) {
            std::size_t bit = count / 2;
            for (; j & bit; bit /= 2)
                j ^= bit;
            j ^= bit;
            if (i < j)
                std::swap(values[i], values[j]);
        }
        for (std::size_t length = 2; length <= count; length *= 2)
            for (std::size_t k = 0; k < length / 2; ++k) {
                const auto factor = twiddle(k, length);
                for (std::size_t base = 0; base < count; base += length) {
                    const auto a = values[base + k], b = factor * values[base + k + length / 2];
                    values[base + k] = a + b;
                    values[base + k + length / 2] = a - b;
                }
            }
    } else {
        std::vector<std::complex<double>> output(count);
        std::vector<std::complex<double>> twiddles;
        twiddles.reserve(count);
        for (std::size_t k = 0; k < count; ++k)
            twiddles.push_back(twiddle(k, count));
        for (std::size_t k = 0; k < count; ++k) {
            std::complex<double> sum = 0, correction = 0;
            for (std::size_t j = 0; j < count; ++j) {
                const auto y = values[j] * twiddles[(k * j) % count] - correction;
                const auto next = sum + y;
                correction = (next - sum) - y;
                sum = next;
            }
            output[k] = sum;
        }
        values = std::move(output);
    }
    std::vector<P> result;
    result.reserve(count);
    for (auto z : values) {
        if (inverse)
            z /= double(count);
        if (!std::isfinite(z.real()) || !std::isfinite(z.imag()))
            throw std::overflow_error("Nonfinite DFT result");
        if (z.imag() == 0)
            result.push_back(AstNode::makeApproximate(z.real()));
        else {
            std::vector<P> parts;
            parts.push_back(AstNode::makeApproximate(z.real()));
            parts.push_back(AstNode::makeApproximate(z.imag()));
            result.push_back(AstNode::makeFunction("complex", std::move(parts)));
        }
    }
    return AstNode::makeFunction("array", std::move(result));
}
bool exponentialOrder(const AstNode &f, const std::string &source) {
    if (!has(f, source))
        return true;
    if (polynomial(f, source, 16))
        return true;
    if (f.type == NodeType::UnaryOperation)
        return exponentialOrder(*f.left, source);
    if (f.type == NodeType::BinaryOperation) {
        if (f.text == "/" && !has(*f.right, source))
            return exponentialOrder(*f.left, source);
        if (f.text == "+" || f.text == "-" || f.text == "*")
            return exponentialOrder(*f.left, source) && exponentialOrder(*f.right, source);
    }
    return f.type == NodeType::FunctionCall && f.arguments.size() == 1 &&
           (f.text == "sin" || f.text == "cos" || f.text == "exp" || f.text == "sinh" ||
            f.text == "cosh") &&
           bool(polynomial(*f.arguments[0], source, 1));
}
bool properRational(const AstNode &f, const std::string &source) {
    if (zero(f))
        return true;
    if (f.type == NodeType::UnaryOperation)
        return properRational(*f.left, source);
    if (f.type != NodeType::BinaryOperation)
        return false;
    if (f.text == "+" || f.text == "-")
        return properRational(*f.left, source) && properRational(*f.right, source);
    if (f.text == "*" && !has(*f.left, source))
        return properRational(*f.right, source);
    if ((f.text == "*" || f.text == "/") && !has(*f.right, source))
        return properRational(*f.left, source);
    if (f.text != "/")
        return false;
    auto numerator = polynomial(*f.left, source, 16),
         denominator = polynomial(*f.right, source, 16);
    return numerator && denominator && numerator->size() < denominator->size();
}
}
bool continuous(const std::string &name) {
    return name == "fourier" || name == "ifourier" || name == "laplace" || name == "ilaplace" ||
           name == "invlaplace" || name == "invfourier";
}
bool handles(const std::string &name) {
    return continuous(name) || name == "fft" || name == "ifft" || name == "dft" || name == "idft";
}
P evaluate(const AstNode &node, const array::ScalarEvaluator &scalar,
           std::vector<std::string> &conditions) {
    if (!continuous(node.text))
        return discrete(node, scalar);
    if (node.arguments.size() != 3)
        throw std::invalid_argument(
            "Transform expects (expression,source_variable,target_variable)");
    for (std::size_t k = 1; k < 3; ++k) {
        const auto &arg = *node.arguments[k];
        if (arg.type != NodeType::Variable || arg.text == "i" || arg.text == "e" ||
            arg.text == "pi" || arg.text == "inf")
            throw std::invalid_argument("Transform requires two distinct nonconstant variables");
    }
    const auto &source = node.arguments[1]->text;
    const auto &target = *node.arguments[2];
    if (source == target.text)
        throw std::invalid_argument("Transform variables must be distinct");
    auto input = scalar(*node.arguments[0]);
    if (array::isArray(*input))
        throw std::invalid_argument("Continuous transform requires one scalar expression");
    if (has(*input, target.text))
        throw std::invalid_argument("Transform input introduced its target variable");
    const auto start = conditions.size();
    P result;
    if (node.text == "laplace")
        result = laplace(*input, source, target, conditions);
    else if (node.text == "ilaplace" || node.text == "invlaplace") {
        result = inverseLaplace(*input, source, target);
        if (result)
            condition(conditions, target.text + " >= 0 (causal inverse)");
    } else {
        condition(conditions, target.text + " is real");
        result = fourier(*input, source, target, node.text != "fourier", conditions);
        if (!result)
            throw std::invalid_argument(
                "Unsupported ordinary Fourier transform; distributions such as Dirac are not supported");
    }
    if (!result) {
        conditions.resize(start);
        if (node.text == "laplace") {
            if (!exponentialOrder(*input, source))
                throw std::invalid_argument(
                    "Unsupported Laplace input or unverified convergence; variable poles and super-exponential growth are rejected");
        } else {
            if (!properRational(*input, source))
                throw std::invalid_argument(
                    "Inverse Laplace requires a proper rational function of degree at most 16");
        }
    }
    return result;
}
}
