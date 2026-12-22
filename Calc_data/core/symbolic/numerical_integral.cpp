#include "numerical_integral.hpp"
#include "../complex_evaluator.hpp"
#include "numeric_program.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>
namespace {
struct State {
    NumericalIntegralOptions options;
    NumericProgram &program;
    std::size_t evaluations = 0;
};
std::complex<double> sample(const AstNode &expression, const std::string &variable, double x,
                            State &state) {
    if (++state.evaluations > state.options.maxEvaluations)
        throw std::runtime_error("Numerical integration evaluation limit reached");
    auto value = state.program.evaluate(x);
    if (!std::isfinite(value.real()) || !std::isfinite(value.imag()))
        throw std::runtime_error("Integral is singular or non-finite on the interval");
    return value;
}
std::complex<double> recurse(const AstNode &e, const std::string &v, double a, double b,
                             std::complex<double> fa, std::complex<double> fm,
                             std::complex<double> fb, std::complex<double> whole, double tol,
                             std::size_t depth, State &state) {
    if (depth >= state.options.maxDepth)
        throw std::runtime_error("Numerical integration recursion limit reached");
    double m = (a + b) / 2.0, lm = (a + m) / 2.0, rm = (m + b) / 2.0;
    auto flm = sample(e, v, lm, state), frm = sample(e, v, rm, state);
    auto left = (m - a) / 6.0 * (fa + 4.0 * flm + fm),
         right = (b - m) / 6.0 * (fm + 4.0 * frm + fb), refined = left + right;
    if (std::abs(refined - whole) <= 15.0 * tol)
        return refined + (refined - whole) / 15.0;
    return recurse(e, v, a, m, fa, flm, fm, left, tol / 2.0, depth + 1, state) +
           recurse(e, v, m, b, fm, frm, fb, right, tol / 2.0, depth + 1, state);
}
}
std::complex<double> numericalIntegral(const AstNode &e, const std::string &v, double a, double b,
                                       const NumericalIntegralOptions &options) {
    if (a == b)
        return {0.0, 0.0};
    double sign = 1.0;
    if (a > b) {
        std::swap(a, b);
        sign = -1.0;
    }
    NumericProgram program(e, v);
    State state{options, program};
    double m = (a + b) / 2.0;
    auto fa = sample(e, v, a, state), fm = sample(e, v, m, state), fb = sample(e, v, b, state);
    auto whole = (b - a) / 6.0 * (fa + 4.0 * fm + fb);
    return sign * recurse(e, v, a, b, fa, fm, fb, whole, options.tolerance, 0, state);
}

std::complex<double> improperNumericalIntegral(const AstNode &expression,
                                               const std::string &variable, InfiniteBound lowerType,
                                               double lowerValue, InfiniteBound upperType,
                                               double upperValue,
                                               const NumericalIntegralOptions &options) {
    if (lowerType == InfiniteBound::Finite && upperType == InfiniteBound::Finite) {
        return numericalIntegral(expression, variable, lowerValue, upperValue, options);
    }

    const double epsilon = 1.0e-8;
    const std::size_t segments = 20000;
    const double left = epsilon;
    const double right = 1.0 - epsilon;
    const double step = (right - left) / static_cast<double>(segments);

    NumericProgram program(expression, variable);
    const auto transformedValue = [&](double parameter) {
        double x = 0.0;
        double jacobian = 0.0;

        if (lowerType == InfiniteBound::NegativeInfinity &&
            upperType == InfiniteBound::PositiveInfinity) {
            const double angle = 3.14159265358979323846 * (parameter - 0.5);

            x = std::tan(angle);
            const double cosine = std::cos(angle);
            jacobian = 3.14159265358979323846 / (cosine * cosine);
        } else if (upperType == InfiniteBound::PositiveInfinity) {
            x = lowerValue + parameter / (1.0 - parameter);
            jacobian = 1.0 / ((1.0 - parameter) * (1.0 - parameter));
        } else if (lowerType == InfiniteBound::NegativeInfinity) {
            x = upperValue - parameter / (1.0 - parameter);
            jacobian = 1.0 / ((1.0 - parameter) * (1.0 - parameter));
        } else {
            throw std::runtime_error("Invalid improper integration bounds");
        }

        const auto value = program.evaluate(x);

        if (!std::isfinite(value.real()) || !std::isfinite(value.imag())) {
            return std::complex<double>(0.0, 0.0);
        }

        return value * jacobian;
    };

    std::complex<double> sum = transformedValue(left) + transformedValue(right);

    for (std::size_t index = 1; index < segments; ++index) {
        const double parameter = left + step * static_cast<double>(index);
        sum += transformedValue(parameter) * (index % 2 == 0 ? 2.0 : 4.0);
    }

    const auto result = sum * step / 3.0;

    if (!std::isfinite(result.real()) || !std::isfinite(result.imag()) ||
        std::abs(result) > 1.0e100) {
        throw std::runtime_error("Improper integral did not converge");
    }

    return result;
}
