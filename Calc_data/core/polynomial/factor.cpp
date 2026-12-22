#include "factor.hpp"

#include "polynomial_convert.hpp"
#include "../symbolic/ast_utils.hpp"
#include "../symbolic/radical.hpp"
#include "../symbolic/simplify.hpp"

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdlib>
#include <set>
#include <stdexcept>
#include <utility>
#include <vector>

namespace {
using RationalKey = std::pair<std::int64_t, std::int64_t>;

std::vector<std::int64_t> positiveDivisors(std::int64_t value) {
    value = std::llabs(value);

    if (value == 0) {
        return {0};
    }

    std::vector<std::int64_t> result;

    for (std::int64_t divisor = 1; divisor <= value / divisor; ++divisor) {
        if (value % divisor != 0) {
            continue;
        }

        result.push_back(divisor);

        if (divisor != value / divisor) {
            result.push_back(value / divisor);
        }
    }

    return result;
}

std::vector<Rational> rationalRootCandidates(const Polynomial &polynomial) {
    if (polynomial.isZero() || polynomial.isConstant()) {
        return {};
    }

    const Rational constant = polynomial.coefficient(0);
    const Rational leading = polynomial.leadingCoefficient();

    if (!constant.isInteger() || !leading.isInteger()) {
        return {};
    }

    std::set<RationalKey> seen;
    std::vector<Rational> result;

    if (constant.isZero()) {
        result.emplace_back(0);
    }

    for (const std::int64_t numerator : positiveDivisors(constant.numerator())) {
        for (const std::int64_t denominator : positiveDivisors(leading.numerator())) {
            if (denominator == 0) {
                continue;
            }

            for (const int sign : {-1, 1}) {
                const Rational candidate(sign * numerator, denominator);

                const RationalKey key(candidate.numerator(), candidate.denominator());

                if (seen.insert(key).second) {
                    result.push_back(candidate);
                }
            }
        }
    }

    return result;
}

Polynomial linearFactor(const Rational &root, const std::string &variable) {
    return Polynomial::monomial(Rational(1), 1, variable) + Polynomial::constant(-root, variable);
}

bool perfectSquare(std::int64_t value, std::int64_t &root) {
    if (value < 0) {
        return false;
    }

    root = static_cast<std::int64_t>(std::sqrt(static_cast<long double>(value)));

    while ((root + 1) <= value / (root + 1)) {
        ++root;
    }

    while (root != 0 && root > value / root) {
        --root;
    }

    return root * root == value;
}

std::unique_ptr<AstNode> makeSet(std::vector<std::unique_ptr<AstNode>> values) {
    return AstNode::makeFunction("set", std::move(values));
}

std::unique_ptr<AstNode> makeSquareRoot(const Rational &value) {
    std::vector<std::unique_ptr<AstNode>> arguments;
    arguments.push_back(AstNode::makeRational(value));

    return AstNode::makeFunction("sqrt", std::move(arguments));
}

std::unique_ptr<AstNode> makeQuadraticRoot(const Rational &negativeB, const Rational &discriminant,
                                           const Rational &denominator, int sign) {
    auto radical = makeSquareRoot(discriminant);

    auto numerator = AstNode::makeBinary(sign < 0 ? "-" : "+", AstNode::makeRational(negativeB),
                                         std::move(radical));

    auto root = AstNode::makeBinary("/", std::move(numerator), AstNode::makeRational(denominator));

    root = simplifyFully(std::move(root));
    root = simplifyRadicals(std::move(root));

    return simplifyFully(std::move(root));
}
}

std::vector<Rational> rationalRootsWithMultiplicity(const Polynomial &polynomial) {
    Polynomial remaining = polynomial;
    std::vector<Rational> roots;

    while (remaining.degree() > 0) {
        bool foundRoot = false;

        for (const Rational &candidate : rationalRootCandidates(remaining)) {
            if (!remaining.evaluate(candidate).isZero()) {
                continue;
            }

            roots.push_back(candidate);
            remaining = remaining.divide(linearFactor(candidate, remaining.variable())).first;

            foundRoot = true;
            break;
        }

        if (!foundRoot) {
            break;
        }
    }

    return roots;
}

std::unique_ptr<AstNode> factorPolynomial(const Polynomial &polynomial) {
    if (polynomial.isZero() || polynomial.isConstant()) {
        return polynomialToAst(polynomial);
    }

    const Rational leading = polynomial.leadingCoefficient();
    Polynomial remaining = polynomial.scaled(Rational(1) / leading);

    std::vector<Rational> roots;

    while (remaining.degree() > 0) {
        bool foundRoot = false;

        for (const Rational &candidate : rationalRootCandidates(remaining)) {
            if (!remaining.evaluate(candidate).isZero()) {
                continue;
            }

            roots.push_back(candidate);
            remaining = remaining.divide(linearFactor(candidate, remaining.variable())).first;

            foundRoot = true;
            break;
        }

        if (!foundRoot) {
            break;
        }
    }

    std::unique_ptr<AstNode> result;

    if (!leading.isOne()) {
        result = AstNode::makeRational(leading);
    }

    for (std::size_t first = 0; first < roots.size();) {
        std::size_t last = first + 1;

        while (last < roots.size() && roots[last] == roots[first]) {
            ++last;
        }

        auto factor = polynomialToAst(linearFactor(roots[first], polynomial.variable()));

        const std::size_t multiplicity = last - first;

        if (multiplicity > 1) {
            factor =
                AstNode::makeBinary("^", std::move(factor),
                                    AstNode::makeInteger(static_cast<std::int64_t>(multiplicity)));
        }

        result = result ? AstNode::makeBinary("*", std::move(result), std::move(factor))
                        : std::move(factor);

        first = last;
    }

    if (remaining.degree() > 0) {
        auto unresolvedFactor = polynomialToAst(remaining);

        result = result ? AstNode::makeBinary("*", std::move(result), std::move(unresolvedFactor))
                        : std::move(unresolvedFactor);
    }

    return result ? std::move(result) : AstNode::makeInteger(1);
}

std::unique_ptr<AstNode> solvePolynomial(const Polynomial &polynomial) {
    if (polynomial.isZero()) {
        throw std::runtime_error("Zero polynomial has infinitely many roots");
    }

    if (polynomial.isConstant()) {
        return makeSet({});
    }

    const auto rationalRoots = rationalRootsWithMultiplicity(polynomial);

    Polynomial remaining = polynomial;

    for (const Rational &root : rationalRoots) {
        remaining = remaining.divide(linearFactor(root, polynomial.variable())).first;
    }

    std::set<RationalKey> seenRationalRoots;
    std::vector<std::unique_ptr<AstNode>> solutions;

    for (const Rational &root : rationalRoots) {
        const RationalKey key(root.numerator(), root.denominator());

        if (seenRationalRoots.insert(key).second) {
            solutions.push_back(AstNode::makeRational(root));
        }
    }

    if (remaining.degree() == 1) {
        const Rational root = -remaining.coefficient(0) / remaining.coefficient(1);

        const RationalKey key(root.numerator(), root.denominator());

        if (seenRationalRoots.insert(key).second) {
            solutions.push_back(AstNode::makeRational(root));
        }
    } else if (remaining.degree() == 2) {
        const Rational a = remaining.coefficient(2);
        const Rational b = remaining.coefficient(1);
        const Rational c = remaining.coefficient(0);

        const Rational discriminant = b * b - Rational(4) * a * c;

        std::int64_t numeratorRoot = 0;
        std::int64_t denominatorRoot = 0;

        const bool isPerfectSquare = discriminant >= Rational(0) &&
                                     perfectSquare(discriminant.numerator(), numeratorRoot) &&
                                     perfectSquare(discriminant.denominator(), denominatorRoot);

        if (isPerfectSquare) {
            const Rational squareRoot(numeratorRoot, denominatorRoot);

            for (const Rational &root :
                 {(-b - squareRoot) / (Rational(2) * a), (-b + squareRoot) / (Rational(2) * a)}) {
                const RationalKey key(root.numerator(), root.denominator());

                if (seenRationalRoots.insert(key).second) {
                    solutions.push_back(AstNode::makeRational(root));
                }
            }
        } else {
            const Rational denominator = Rational(2) * a;

            solutions.push_back(makeQuadraticRoot(-b, discriminant, denominator, -1));

            solutions.push_back(makeQuadraticRoot(-b, discriminant, denominator, 1));
        }
    } else if (remaining.degree() > 2) {
        throw std::runtime_error("Remaining irreducible factor degree exceeds 2");
    }

    return makeSet(std::move(solutions));
}

std::unique_ptr<AstNode> numericalRoots(const Polynomial &polynomial, double tolerance,
                                        std::size_t maxIterations) {
    if (polynomial.degree() < 1) {
        return makeSet({});
    }

    const int degree = polynomial.degree();
    const double leading = polynomial.leadingCoefficient().toDouble();

    const double angleStep = 2.0 * 3.14159265358979323846 / static_cast<double>(degree);

    double radius = 1.0;

    for (int exponent = 0; exponent < degree; ++exponent) {
        radius =
            std::max(radius, 1.0 + std::abs(polynomial.coefficient(exponent).toDouble() / leading));
    }

    std::vector<std::complex<double>> roots;
    roots.reserve(static_cast<std::size_t>(degree));

    for (int index = 0; index < degree; ++index) {
        roots.push_back(std::polar(radius, angleStep * static_cast<double>(index) + 0.2));
    }

    const auto evaluate = [&](const std::complex<double> &value) {
        std::complex<double> result = leading;

        for (int exponent = degree - 1; exponent >= 0; --exponent) {
            result = result * value + polynomial.coefficient(exponent).toDouble();
        }

        return result;
    };

    bool converged = false;

    for (std::size_t iteration = 0; iteration < maxIterations; ++iteration) {
        double largestChange = 0.0;
        std::vector<std::complex<double>> next = roots;

        for (int index = 0; index < degree; ++index) {
            std::complex<double> denominator = 1.0;

            for (int other = 0; other < degree; ++other) {
                if (other != index) {
                    denominator *= roots[index] - roots[other];
                }
            }

            if (std::abs(denominator) < tolerance) {
                denominator = {tolerance, tolerance};
            }

            const std::complex<double> correction = evaluate(roots[index]) / denominator;

            next[index] = roots[index] - correction;
            largestChange = std::max(largestChange, std::abs(correction));
        }

        roots = std::move(next);

        if (largestChange < tolerance) {
            converged = true;
            break;
        }
    }

    if (!converged) {
        throw std::runtime_error("Numerical root solver did not converge");
    }

    std::sort(roots.begin(), roots.end(), [](const auto &left, const auto &right) {
        if (std::abs(left.real() - right.real()) > 1.0e-10) {
            return left.real() < right.real();
        }

        return left.imag() < right.imag();
    });

    std::vector<std::unique_ptr<AstNode>> values;

    for (auto root : roots) {
        if (std::abs(root.real()) < tolerance) {
            root.real(0.0);
        }

        if (std::abs(root.imag()) < tolerance) {
            root.imag(0.0);
        }

        if (root.imag() == 0.0) {
            values.push_back(AstNode::makeApproximate(root.real()));
            continue;
        }

        std::vector<std::unique_ptr<AstNode>> components;
        components.push_back(AstNode::makeApproximate(root.real()));
        components.push_back(AstNode::makeApproximate(root.imag()));

        values.push_back(AstNode::makeFunction("complex", std::move(components)));
    }

    return makeSet(std::move(values));
}
