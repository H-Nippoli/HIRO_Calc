#include "scientific_commands.hpp"
#include "../complex_evaluator.hpp"
#include "../number/modulo.hpp"
#include "../symbolic/ast_utils.hpp"
#include "../symbolic/numeric_program.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace dentaku::scientific {
namespace {
constexpr double pi = 3.14159265358979323846;
double finite(double v) {
    if (!std::isfinite(v))
        throw std::runtime_error("Non-finite numeric result");
    return v;
}
double real(const AstNode &ast) {
    auto v = evaluateComplexAst(ast, {}, AngleMode::Radians);
    if (v.imag() != 0)
        throw std::invalid_argument("Expected a real number");
    return finite(v.real());
}
int integer(double v, int lo, int hi) {
    if (!std::isfinite(v) || std::floor(v) != v || v < lo || v > hi)
        throw std::invalid_argument("Integer argument outside supported range");
    return int(v);
}
std::string variable(const AstNode &node) {
    if (node.type != NodeType::Variable || node.text == "pi" || node.text == "e" ||
        node.text == "i")
        throw std::invalid_argument("Expected a variable name");
    return node.text;
}
double at(NumericProgram &program, double x, double second = 0) {
    auto v = program.evaluate(x, second);
    if (v.imag() != 0)
        throw std::runtime_error("Numeric function outside real domain");
    return finite(v.real());
}
std::unique_ptr<AstNode> value(double v) {
    return AstNode::makeApproximate(finite(v));
}
bool hasFreeVariable(const AstNode &node) {
    if (node.type == NodeType::Variable && node.text != "pi" && node.text != "e" &&
        node.text != "i")
        return true;
    if (node.left && hasFreeVariable(*node.left))
        return true;
    if (node.right && hasFreeVariable(*node.right))
        return true;
    return std::any_of(node.arguments.begin(), node.arguments.end(),
                       [](const auto &arg) { return hasFreeVariable(*arg); });
}
bool hasNonRealConstant(const AstNode &node) {
    if (node.type == NodeType::Variable &&
        (node.text == "i" || node.text == "j" || node.text == "inf" || node.text == "infinity"))
        return true;
    if (node.left && hasNonRealConstant(*node.left))
        return true;
    if (node.right && hasNonRealConstant(*node.right))
        return true;
    return std::any_of(node.arguments.begin(), node.arguments.end(),
                       [](const auto &arg) { return hasNonRealConstant(*arg); });
}
Rational exactNumber(const AstNode &node) {
    if (node.numberValue.isExact())
        return node.numberValue.rational();
    if (node.numberValue.kind() == NumberKind::DecimalLiteral)
        return Rational::fromDecimal(node.numberValue.toString());
    throw std::invalid_argument("mod cannot preserve this inexact input as a Rational");
}
Rational moduloLiteral(const std::string &text) {
    try {
        const auto exponentAt = text.find_first_of("eE");
        if (exponentAt == std::string::npos)
            return Rational::fromDecimal(text);
        const auto exponent = std::stoll(text.substr(exponentAt + 1));
        if (exponent < -18 || exponent > 18)
            throw std::out_of_range("mod exponent");
        const auto mantissa = Rational::fromDecimal(text.substr(0, exponentAt));
        const auto scale = Rational(10).pow(static_cast<unsigned>(std::abs(exponent)));
        return exponent < 0 ? mantissa / scale : mantissa * scale;
    } catch (const std::exception &) {
        throw std::overflow_error("Exact mod input exceeds normal range; use 32/48-digit mode");
    }
}
// Convert decimal tokens before the ordinary scalar simplifier can round a
// unary minus or arithmetic operation through binary64. Keep symbolic nodes.
void prepareModuloLiterals(std::unique_ptr<AstNode> &argument) {
    const auto &node = *argument;
    if (node.type == NodeType::Number && node.numberValue.kind() == NumberKind::DecimalLiteral)
        argument = AstNode::makeRational(moduloLiteral(node.numberValue.toString()));
    else if (node.type == NodeType::UnaryOperation && node.left &&
             (node.text == "-" || node.text == "+") && node.left->type == NodeType::Number &&
             node.left->numberValue.kind() == NumberKind::DecimalLiteral) {
        auto text = node.left->numberValue.toString();
        if (node.text == "-")
            text = text.front() == '-' ? text.substr(1) : "-" + text;
        argument = AstNode::makeRational(moduloLiteral(text));
    } else {
        if (argument->left)
            prepareModuloLiterals(argument->left);
        if (argument->right)
            prepareModuloLiterals(argument->right);
        for (auto &child : argument->arguments)
            prepareModuloLiterals(child);
    }
}
std::unique_ptr<AstNode> prepareModuloArgument(const AstNode &node) {
    auto result = cloneAst(node);
    prepareModuloLiterals(result);
    return result;
}
std::vector<double> data(const AstNode &node, const array::ScalarEvaluator &scalar) {
    auto a = scalar(node);
    if (!array::isArray(*a) || a->arguments.empty() || a->arguments.size() > 64)
        throw std::invalid_argument("Expected a nonempty vector of at most 64 values");
    std::vector<double> values;
    values.reserve(a->arguments.size());
    for (const auto &item : a->arguments)
        values.push_back(real(*item));
    return values;
}
double binomial(int k, int n, double p) {
    if (p < 0 || p > 1)
        throw std::invalid_argument("Probability must be between 0 and 1");
    if (k < 0 || k > n)
        return 0;
    if (p == 0)
        return k == 0 ? 1 : 0;
    if (p == 1)
        return k == n ? 1 : 0;
    return std::exp(std::lgamma(n + 1.) - std::lgamma(k + 1.) - std::lgamma(n - k + 1.) +
                    k * std::log(p) + (n - k) * std::log1p(-p));
}
using Coefficients = std::vector<Rational>;
bool dependent(const Coefficients &v) {
    return std::any_of(v.begin() + 1, v.end(), [](const Rational &n) { return !n.isZero(); });
}
bool coefficients(const AstNode &node, const std::vector<std::string> &vars, Coefficients &out) {
    out.assign(vars.size() + 1, Rational(0));
    if (node.type == NodeType::Number) {
        if (!node.numberValue.isExact())
            return false;
        out[0] = node.numberValue.rational();
        return true;
    }
    if (node.type == NodeType::Variable) {
        auto it = std::find(vars.begin(), vars.end(), node.text);
        if (it == vars.end())
            return false;
        out[1 + std::size_t(it - vars.begin())] = Rational(1);
        return true;
    }
    if (node.type == NodeType::UnaryOperation && node.left) {
        if (!coefficients(*node.left, vars, out))
            return false;
        if (node.text == "-")
            for (auto &v : out)
                v = -v;
        return node.text == "+" || node.text == "-";
    }
    if (node.type != NodeType::BinaryOperation || !node.left || !node.right)
        return false;
    Coefficients a, b;
    if (!coefficients(*node.left, vars, a) || !coefficients(*node.right, vars, b))
        return false;
    if (node.text == "+" || node.text == "-" || node.text == "=") {
        for (std::size_t i = 0; i < out.size(); ++i)
            out[i] = node.text == "+" ? a[i] + b[i] : a[i] - b[i];
        return true;
    }
    if (node.text == "*") {
        if (dependent(a) && dependent(b))
            return false;
        if (dependent(b))
            std::swap(a, b);
        for (std::size_t i = 0; i < out.size(); ++i)
            out[i] = a[i] * b[0];
        return true;
    }
    if (node.text == "/" && !dependent(b)) {
        if (b[0].isZero())
            throw std::invalid_argument("Division by zero in linear system");
        for (std::size_t i = 0; i < out.size(); ++i)
            out[i] = a[i] / b[0];
        return true;
    }
    if (node.text == "^" && !dependent(b) && b[0].isInteger() && (b[0].isZero() || b[0].isOne())) {
        if (b[0].isZero())
            out[0] = Rational(1);
        else
            out = std::move(a);
        return true;
    }
    return false;
}
}
bool handles(const std::string &name) {
    static const char *names[] = {
        "ndiff",       "nsolve",     "seq",       "recseq",         "sum",
        "mean",        "median",     "variance",  "samplevariance", "stdev",
        "samplestdev", "min",        "max",       "factorial",      "ncr",
        "npr",         "normalpdf",  "normalcdf", "binompdf",       "binomcdf",
        "poissonpdf",  "poissoncdf", "mod"};
    return std::any_of(std::begin(names), std::end(names),
                       [&](const char *n) { return name == n; });
}
std::unique_ptr<AstNode> linearSystem(const AstNode &eq, const AstNode &variables) {
    if (!array::isArray(eq) || !array::isArray(variables) || variables.arguments.empty() ||
        variables.arguments.size() > 8 || eq.arguments.size() > 8)
        throw std::invalid_argument("solve expects 1 to 8 equations and variables");
    std::vector<std::string> vars;
    for (const auto &v : variables.arguments) {
        auto name = variable(*v);
        if (std::find(vars.begin(), vars.end(), name) != vars.end())
            throw std::invalid_argument("Duplicate system variable");
        vars.push_back(name);
    }
    std::vector<Coefficients> matrix;
    for (const auto &equation : eq.arguments) {
        Coefficients row;
        if (!coefficients(*equation, vars, row))
            return nullptr;
        matrix.push_back(std::move(row));
    }
    std::size_t pivotRow = 0;
    std::vector<std::size_t> pivots(vars.size(), matrix.size());
    for (std::size_t col = 1; col <= vars.size(); ++col) {
        std::size_t row = pivotRow;
        while (row < matrix.size() && matrix[row][col].isZero())
            ++row;
        if (row == matrix.size())
            continue;
        std::swap(matrix[row], matrix[pivotRow]);
        auto divisor = matrix[pivotRow][col];
        for (auto &v : matrix[pivotRow])
            v /= divisor;
        for (std::size_t r = 0; r < matrix.size(); ++r)
            if (r != pivotRow) {
                auto multiplier = matrix[r][col];
                if (multiplier.isZero())
                    continue;
                for (std::size_t c = 0; c <= vars.size(); ++c)
                    matrix[r][c] -= multiplier * matrix[pivotRow][c];
            }
        pivots[col - 1] = pivotRow++;
    }
    for (const auto &row : matrix)
        if (!dependent(row) && !row[0].isZero())
            throw std::runtime_error("Linear system has no solution");
    if (pivotRow != vars.size())
        throw std::runtime_error("Linear system has infinitely many solutions");
    std::vector<std::unique_ptr<AstNode>> answer;
    for (auto row : pivots)
        answer.push_back(AstNode::makeRational(-matrix[row][0]));
    return AstNode::makeFunction("array", std::move(answer));
}
std::unique_ptr<AstNode> evaluate(const AstNode &node, const array::ScalarEvaluator &scalar) {
    const auto &name = node.text;
    const auto &args = node.arguments;
    auto count = [&](std::size_t lo, std::size_t hi) {
        if (args.size() < lo || args.size() > hi)
            throw std::invalid_argument("Invalid argument count for " + name);
    };
    auto number = [&](std::size_t i) { return real(*scalar(*args.at(i))); };
    if (name == "mod") {
        count(2, 2);
        auto a = scalar(*prepareModuloArgument(*args[0]));
        auto b = scalar(*prepareModuloArgument(*args[1]));
        if (hasNonRealConstant(*a) || hasNonRealConstant(*b))
            throw std::invalid_argument("mod requires real arguments");
        if (hasFreeVariable(*a) || hasFreeVariable(*b)) {
            if (!hasFreeVariable(*b) && real(*b) == 0)
                throw std::domain_error("mod divisor must not be zero");
            std::vector<std::unique_ptr<AstNode>> symbolic;
            symbolic.push_back(std::move(a));
            symbolic.push_back(std::move(b));
            return AstNode::makeFunction("mod", std::move(symbolic));
        }
        if (a->type == NodeType::Number && b->type == NodeType::Number &&
            a->numberValue.kind() != NumberKind::ApproximateReal &&
            b->numberValue.kind() != NumberKind::ApproximateReal) {
            return AstNode::makeRational(
                dentaku::number::exactModulo(exactNumber(*a), exactNumber(*b)));
        }
        return value(dentaku::number::realModulo(real(*a), real(*b)));
    }
    if (name == "ndiff") {
        count(3, 4);
        const auto var = variable(*args[1]);
        auto expr = scalar(*args[0]);
        NumericProgram program(*expr, var);
        const double x = number(2);
        const int order = args.size() == 4 ? integer(number(3), 1, 2) : 1;
        double h = std::pow(std::numeric_limits<double>::epsilon(), order == 1 ? 1. / 3 : 1. / 4) *
                   std::max(1., std::abs(x));
        const double center = at(program, x);
        auto estimate = [&](double step) {
            if (x + step == x || x - step == x)
                throw std::runtime_error("Derivative step below numeric resolution");
            const double left = at(program, x - step), right = at(program, x + step);
            return order == 1 ? (right - left) / (2 * step)
                              : ((right - center) + (left - center)) / (step * step);
        };
        const double coarse = estimate(h), fine = estimate(h / 2), result = (4 * fine - coarse) / 3;
        if (order == 1 &&
            std::abs((at(program, x + h) - center) / h - (center - at(program, x - h)) / h) >
                1e-3 * (1 + std::abs(result)))
            throw std::runtime_error("Derivative is not defined at this corner");
        if (std::abs(fine - coarse) > 1e-4 * (1 + std::abs(result)))
            throw std::runtime_error("Numerical derivative did not converge");
        return value(result);
    }
    if (name == "nsolve") {
        count(4, 4);
        const auto var = variable(*args[1]);
        auto expr = args[0]->type == NodeType::BinaryOperation && args[0]->text == "="
                        ? AstNode::makeBinary("-", scalar(*args[0]->left), scalar(*args[0]->right))
                        : scalar(*args[0]);
        NumericProgram program(*expr, var);
        double lo = number(2), hi = number(3);
        if (!(lo < hi))
            throw std::invalid_argument("nsolve requires lower < upper");
        double a = at(program, lo), b = at(program, hi);
        if (a == 0)
            return value(lo);
        if (b == 0)
            return value(hi);
        if (std::signbit(a) == std::signbit(b))
            throw std::invalid_argument("Root must be bracketed by opposite signs");
        const double tolerance = std::max(std::numeric_limits<double>::denorm_min(),
                                          1e-10 * std::min(std::abs(a), std::abs(b)));
        for (unsigned i = 0; i < 100; ++i) {
            const double mid = lo + (hi - lo) / 2, f = at(program, mid);
            if (std::abs(f) <= tolerance)
                return value(mid);
            if (mid == lo || mid == hi)
                break;
            if (std::signbit(f) == std::signbit(a)) {
                lo = mid;
                a = f;
            } else {
                hi = mid;
                b = f;
            }
        }
        throw std::runtime_error("Root did not converge (possible discontinuity)");
    }
    if (name == "seq" || name == "recseq") {
        const bool recursive = name == "recseq";
        count(recursive ? 6 : 4, recursive ? 6 : 5);
        const auto var = variable(*args[1]), previous = recursive ? variable(*args[2]) : "";
        if (var == previous)
            throw std::invalid_argument("Sequence variables must be different");
        const int first = integer(number(recursive ? 4 : 2), -1000000, 1000000),
                  last = integer(number(recursive ? 5 : 3), -1000000, 1000000);
        const int step = recursive || args.size() == 4 ? 1 : integer(number(4), -1000000, 1000000);
        if (step == 0 || (last - first) * double(step) < 0)
            throw std::invalid_argument("Invalid sequence step");
        const int terms = (last - first) / step + 1;
        if (terms > 64)
            throw std::length_error("Sequence limit is 64 terms");
        auto expr = scalar(*args[0]);
        NumericProgram program(*expr, var, previous);
        double current = recursive ? number(3) : 0;
        std::vector<std::unique_ptr<AstNode>> result;
        result.reserve(terms);
        for (int i = 0, n = first; i < terms; ++i, n += step) {
            if (!recursive)
                current = at(program, n);
            result.push_back(value(current));
            if (recursive && i + 1 < terms)
                current = at(program, n, current);
        }
        return AstNode::makeFunction("array", std::move(result));
    }
    if (name == "sum" || name == "mean" || name == "median" || name == "variance" ||
        name == "samplevariance" || name == "stdev" || name == "samplestdev" || name == "min" ||
        name == "max") {
        count(1, 1);
        auto values = data(*args[0], scalar);
        double mean = 0, m2 = 0, total = 0, compensation = 0;
        unsigned n = 0;
        for (double v : values) {
            ++n;
            const double delta = v - mean;
            mean += delta / n;
            m2 += delta * (v - mean);
            const double y = v - compensation, t = total + y;
            compensation = (t - total) - y;
            total = t;
        }
        if (name == "sum")
            return value(total);
        if (name == "mean")
            return value(mean);
        if (name == "min")
            return value(*std::min_element(values.begin(), values.end()));
        if (name == "max")
            return value(*std::max_element(values.begin(), values.end()));
        if (name == "median") {
            std::sort(values.begin(), values.end());
            return value(n % 2 ? values[n / 2] : values[n / 2 - 1] / 2 + values[n / 2] / 2);
        }
        const bool sample = name == "samplevariance" || name == "samplestdev";
        if (sample && n < 2)
            throw std::invalid_argument("Sample variance needs at least two values");
        double variance = std::max(0., m2 / (n - (sample ? 1 : 0)));
        return value(name == "stdev" || name == "samplestdev" ? std::sqrt(variance) : variance);
    }
    if (name == "factorial" || name == "ncr" || name == "npr") {
        count(name == "factorial" ? 1 : 2, name == "factorial" ? 1 : 2);
        const int n = integer(number(0), 0, 1000000),
                  r = name == "factorial" ? n : integer(number(1), 0, n);
        const int k = name == "ncr" ? std::min(r, n - r) : r;
        Rational exact(1);
        if (k <= 20) {
            try {
                for (int i = 1; i <= k; ++i) {
                    exact *= Rational(n - k + i);
                    if (name == "ncr")
                        exact /= Rational(i);
                }
                return AstNode::makeRational(exact);
            } catch (const std::overflow_error &) {
            }
        }
        const double logValue = std::lgamma(n + 1.) - std::lgamma(n - r + 1.) -
                                (name == "ncr" ? std::lgamma(r + 1.) : 0.);
        return value(std::exp(logValue));
    }
    if (name == "normalpdf" || name == "normalcdf") {
        count(1, 3);
        if (args.size() == 2)
            throw std::invalid_argument("normal expects x or x,mean,standard_deviation");
        const double x = number(0), mean = args.size() == 3 ? number(1) : 0,
                     sd = args.size() == 3 ? number(2) : 1;
        if (sd <= 0)
            throw std::invalid_argument("Standard deviation must be positive");
        const double z = (x - mean) / sd;
        return value(name == "normalpdf" ? std::exp(-.5 * z * z) / (sd * std::sqrt(2 * pi))
                                         : .5 * std::erfc(-z / std::sqrt(2.)));
    }
    if (name == "binompdf" || name == "binomcdf") {
        count(3, 3);
        const int n = integer(number(0), 0, 100000), k = integer(number(2), -1, 100000);
        const double p = number(1);
        if (p < 0 || p > 1)
            throw std::invalid_argument("Probability must be between 0 and 1");
        if (name == "binompdf")
            return value(binomial(k, n, p));
        if (k < 0)
            return value(0);
        if (k >= n)
            return value(1);
        if (p == 0)
            return value(1);
        if (p == 1)
            return value(0);
        if ((k < n * p ? k + 1 : n - k) > 4096)
            throw std::length_error("Binomial CDF evaluation limit");
        double sum = 0;
        // Sum the shorter tail. No recursion and no allocation per probability.
        if (k < n * p) {
            double term = binomial(k, n, p);
            sum = term;
            for (int i = k; i > 0; --i) {
                term *= double(i) / (n - i + 1) * (1 - p) / p;
                sum += term;
            }
        } else {
            double term = binomial(k + 1, n, p);
            sum = term;
            for (int i = k + 1; i < n; ++i) {
                term *= double(n - i) / (i + 1) * p / (1 - p);
                sum += term;
            }
            sum = 1 - sum;
        }
        return value(std::clamp(sum, 0., 1.));
    }
    if (name == "poissonpdf" || name == "poissoncdf") {
        count(2, 2);
        const double lambda = number(0);
        const int k = integer(number(1), -1, 4096);
        if (lambda < 0)
            throw std::invalid_argument("Poisson mean must be nonnegative");
        auto pmf = [&](int i) {
            return lambda == 0 ? (i == 0 ? 1. : 0.)
                               : std::exp(-lambda + i * std::log(lambda) - std::lgamma(i + 1.));
        };
        if (k < 0)
            return value(0);
        if (name == "poissonpdf")
            return value(pmf(k));
        if (lambda == 0)
            return value(1);
        const int mode = lambda > k ? k : int(std::floor(lambda));
        const double center = pmf(mode);
        double sum = center, term = center;
        for (int i = mode; i > 0; --i) {
            term *= i / lambda;
            sum += term;
        }
        term = center;
        for (int i = mode; i < k; ++i) {
            term *= lambda / (i + 1);
            sum += term;
        }
        return value(std::clamp(sum, 0., 1.));
    }
    throw std::invalid_argument("Unknown scientific command");
}
}
