#include "analysis.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace dentaku::graph {
namespace {
using Function = std::function<double(double)>;
constexpr int scanIntervals = 512;
struct Budget {
    std::size_t used = 0, limit;
    void take(std::size_t amount = 1) {
        if (amount > limit - used)
            throw std::runtime_error("Evaluation limit reached; narrow the interval");
        used += amount;
    }
};
double golden(const Function &f, double a, double b) {
    constexpr double ratio = .6180339887498948482;
    double c = b - ratio * (b - a), d = a + ratio * (b - a);
    double fc = f(c), fd = f(d);
    for (int i = 0; i < 64 && b - a > 1e-11 * (1 + std::abs(a) + std::abs(b)); ++i) {
        if (fc < fd) {
            b = d;
            d = c;
            fd = fc;
            c = b - ratio * (b - a);
            fc = f(c);
        } else {
            a = c;
            c = d;
            fc = fd;
            d = a + ratio * (b - a);
            fd = f(d);
        }
    }
    return (a + b) / 2;
}
std::vector<double> roots(const Function &f, double a, double b) {
    std::vector<double> xs(scanIntervals + 1), ys(scanIntervals + 1), result;
    for (int i = 0; i <= scanIntervals; ++i) {
        xs[i] = a + (b - a) * (double(i) / scanIntervals);
        ys[i] = f(xs[i]);
    }
    if (std::all_of(ys.begin(), ys.end(), [](double y) { return y == 0; }))
        throw std::runtime_error("Coincident curves or identically zero: roots are not isolated");
    auto add = [&](double x, double scale) {
        const double y = f(x);
        if (!std::isfinite(y) || std::abs(y) > 1e-8 * std::max(1e-300, scale))
            return;
        for (double old : result)
            if (std::abs(old - x) < 1e-7 * std::max(1.0, b - a))
                return;
        if (result.size() >= 64)
            throw std::runtime_error("Too many roots; narrow the interval");
        result.push_back(x);
    };
    for (int i = 0; i <= scanIntervals; ++i) {
        if (!std::isfinite(ys[i]))
            continue;
        if (ys[i] == 0)
            add(xs[i], 1);
        if ((i == 0 || i == scanIntervals) && std::isfinite(ys[i == 0 ? 1 : i - 1]) &&
            std::abs(ys[i]) < 1e-10 * std::abs(ys[i == 0 ? 1 : i - 1]))
            add(xs[i], std::abs(ys[i == 0 ? 1 : i - 1]));
        if (i && std::isfinite(ys[i - 1]) && std::signbit(ys[i]) != std::signbit(ys[i - 1])) {
            double lo = xs[i - 1], hi = xs[i], flo = ys[i - 1];
            bool valid = true;
            for (int n = 0; n < 70; ++n) {
                double mid = lo + (hi - lo) / 2, value = f(mid);
                if (!std::isfinite(value)) {
                    valid = false;
                    break;
                }
                if (value == 0) {
                    lo = hi = mid;
                    break;
                }
                if (std::signbit(value) == std::signbit(flo)) {
                    lo = mid;
                    flo = value;
                } else
                    hi = mid;
                if (hi - lo <= 1e-12 * (1 + std::abs(mid)))
                    break;
            }
            if (valid)
                add((lo + hi) / 2, std::max(std::abs(ys[i]), std::abs(ys[i - 1])));
        }
        // Even-multiplicity zeros have no sign change. Refine local minima of |f|.
        if (i > 0 && i < scanIntervals && std::isfinite(ys[i - 1]) && std::isfinite(ys[i + 1]) &&
            std::abs(ys[i]) < std::abs(ys[i - 1]) && std::abs(ys[i]) <= std::abs(ys[i + 1])) {
            auto absolute = [&](double x) { return std::abs(f(x)); };
            add(golden(absolute, xs[i - 1], xs[i + 1]),
                std::max(std::abs(ys[i - 1]), std::abs(ys[i + 1])));
        }
    }
    std::sort(result.begin(), result.end());
    return result;
}
double derivative(const Function &f, double x) {
    double h = std::cbrt(std::numeric_limits<double>::epsilon()) * (1 + std::abs(x));
    // The coarse/fine estimates and one-sided corner check share several
    // sample coordinates. Keep their original values and formula order while
    // evaluating each distinct coordinate only once.
    std::array<double, 7> sampleX{}, sampleY{};
    std::size_t sampleCount = 0;
    auto sample = [&](double at) {
        for (std::size_t i = 0; i < sampleCount; ++i)
            if (sampleX[i] == at)
                return sampleY[i];
        const double value = f(at);
        if (sampleCount < sampleX.size()) {
            sampleX[sampleCount] = at;
            sampleY[sampleCount] = value;
            ++sampleCount;
        }
        return value;
    };
    auto estimate = [&](double step) {
        return (sample(x - 2 * step) - 8 * sample(x - step) + 8 * sample(x + step) -
                sample(x + 2 * step)) /
               (12 * step);
    };
    double coarse = estimate(h), fine = estimate(h / 2);
    // One-sided slopes also detect a corner that symmetric differences would hide.
    double center = sample(x), left = (center - sample(x - h)) / h,
           right = (sample(x + h) - center) / h;
    if (!std::isfinite(coarse) || !std::isfinite(fine) || !std::isfinite(left) ||
        !std::isfinite(right) || std::abs(coarse - fine) > 1e-4 * (1 + std::abs(fine)) ||
        std::abs(left - right) > 1e-3 * (1 + std::abs(fine)))
        throw std::runtime_error("Derivative undefined or unresolved at this point");
    return fine;
}
std::pair<double, double> integrate(const Function &f, double a, double b) {
    if (a == b)
        return {0, 0};
    const double sign = a < b ? 1 : -1;
    if (a > b)
        std::swap(a, b);
    struct Interval {
        double a, b, fa, fm, fb, whole, tolerance;
        int depth;
    };
    std::vector<Interval> pending;
    double coarse = 0;
    double lo = a + (b - a) * 0 / 32;
    double fa = f(lo);
    for (int i = 0; i < 32; ++i) {
        double hi = a + (b - a) * (i + 1) / 32;
        double fm = f((lo + hi) / 2), fb = f(hi);
        if (!std::isfinite(fa) || !std::isfinite(fm) || !std::isfinite(fb))
            throw std::runtime_error("Integral contains an undefined value");
        double whole = (hi - lo) / 6 * (fa + 4 * fm + fb);
        coarse += whole;
        pending.push_back({lo, hi, fa, fm, fb, whole, 0, 0});
        lo = hi;
        fa = fb;
    }
    const double tolerance = 1e-8 * std::max(1.0, std::abs(coarse));
    for (auto &interval : pending)
        interval.tolerance = tolerance / 32;
    double sum = 0, error = 0;
    while (!pending.empty()) {
        const auto i = pending.back();
        pending.pop_back();
        double middle = (i.a + i.b) / 2, fl = f((i.a + middle) / 2), fr = f((middle + i.b) / 2);
        if (!std::isfinite(fl) || !std::isfinite(fr))
            throw std::runtime_error("Integral contains an undefined value");
        double left = (middle - i.a) / 6 * (i.fa + 4 * fl + i.fm);
        double right = (i.b - middle) / 6 * (i.fm + 4 * fr + i.fb);
        double delta = left + right - i.whole;
        if (!std::isfinite(delta))
            throw std::runtime_error("Integral overflow");
        bool alias = false;
        if (std::abs(delta) <= 15 * i.tolerance) {
            const double low = std::min({i.fa, i.fm, i.fb, fl, fr});
            const double high = std::max({i.fa, i.fm, i.fb, fl, fr});
            if (high - low <= 1e-7 * (1 + std::abs(low))) {
                double probe = f(i.a + (i.b - i.a) * .3819660112501051518);
                if (!std::isfinite(probe))
                    throw std::runtime_error("Integral contains an undefined value");
                alias = std::abs(probe - (low + high) / 2) * (i.b - i.a) > i.tolerance;
            }
        }
        if (!alias && std::abs(delta) <= 15 * i.tolerance) {
            sum += left + right + delta / 15;
            error += std::abs(delta) / 15;
        } else {
            if (i.depth >= 20 || middle == i.a || middle == i.b)
                throw std::runtime_error("Integral did not converge; split or narrow the interval");
            pending.push_back({middle, i.b, i.fm, fr, i.fb, right, i.tolerance / 2, i.depth + 1});
            pending.push_back({i.a, middle, i.fa, fl, i.fm, left, i.tolerance / 2, i.depth + 1});
        }
    }
    if (!std::isfinite(sum))
        throw std::runtime_error("Integral overflow");
    return {sign * sum, error};
}
}
AnalysisResult analyze(const std::vector<CurveProgram> &programs, const Viewport &view,
                       const AnalysisRequest &request) {
    AnalysisResult result;
    Budget budget{0, request.evaluationLimit};
    try {
        view.validate();
        if (int(request.kind) < 0 || int(request.kind) > 7)
            throw std::runtime_error("Invalid analysis operation");
        if (programs.empty() || request.first >= programs.size())
            throw std::runtime_error("Select a plotted curve");
        if (!std::isfinite(request.lower) || !std::isfinite(request.upper) ||
            !std::isfinite(request.at) || !std::isfinite(request.upper - request.lower))
            throw std::runtime_error("Invalid analysis bounds");
        const auto &curve = programs[request.first];
        auto coordinate = [&](const CurveProgram &p, double u) {
            budget.take(p.mode == CurveMode::Parametric ? 2 : 1);
            return p.point(u, view);
        };
        auto y = [&](double x) {
            budget.take();
            return curve.first.evaluate(x).value_or(std::numeric_limits<double>::quiet_NaN());
        };
        if (request.kind == AnalysisKind::Table) {
            if (!(request.step > 0) || !std::isfinite(request.step) ||
                request.upper < request.lower || request.lower + request.step == request.lower)
                throw std::runtime_error("Table needs lower <= upper and a positive step");
            double count = std::floor((request.upper - request.lower) / request.step + 1e-10) + 1;
            if (!std::isfinite(count) || count > request.tableLimit || count < 1)
                throw std::runtime_error(
                    "Table row limit; increase the step or narrow the interval");
            for (std::size_t i = 0; i < std::size_t(count); ++i) {
                double u = request.lower + i * request.step;
                TableRow row{u, {}};
                for (const auto &p : programs)
                    row.points.push_back(coordinate(p, u));
                result.table.push_back(std::move(row));
            }
        } else if (request.kind == AnalysisKind::Tangent) {
            if (curve.mode == CurveMode::Sequence)
                throw std::runtime_error("A discrete sequence has no tangent");
            auto point = coordinate(curve, request.at);
            if (!point)
                throw std::runtime_error("Undefined trace point");
            double slope;
            if (curve.mode == CurveMode::Cartesian)
                slope = derivative(y, request.at);
            else {
                auto component = [&](double t, bool horizontal) {
                    auto p = coordinate(curve, t);
                    return p ? (horizontal ? p->x : p->y)
                             : std::numeric_limits<double>::quiet_NaN();
                };
                double dx = derivative([&](double t) { return component(t, true); }, request.at);
                double dy = derivative([&](double t) { return component(t, false); }, request.at);
                if (std::abs(dx) < 1e-10) {
                    if (std::abs(dy) < 1e-10)
                        throw std::runtime_error("Singular tangent at this parameter");
                    result.verticalTangent = true;
                    slope = 0;
                } else
                    slope = dy / dx;
            }
            if (!std::isfinite(slope))
                throw std::runtime_error("Slope overflow");
            result.points.push_back(*point);
            if (!result.verticalTangent)
                result.value = slope;
        } else {
            if (curve.mode != CurveMode::Cartesian)
                throw std::runtime_error(
                    "Select y=f(x) for roots, extrema, intersections and dx integrals");
            auto difference = [&](double x) {
                double first = y(x);
                budget.take();
                auto second = programs[request.second].first.evaluate(x);
                return second ? first - *second : std::numeric_limits<double>::quiet_NaN();
            };
            const bool pair =
                request.kind == AnalysisKind::Intersections || request.kind == AnalysisKind::Area;
            if (pair && (request.second >= programs.size() || request.first == request.second ||
                         programs[request.second].mode != CurveMode::Cartesian))
                throw std::runtime_error("Select two different y=f(x) curves");
            if (request.kind == AnalysisKind::Integral || request.kind == AnalysisKind::Area) {
                auto area = [&](double x) { return std::abs(difference(x)); };
                auto integral =
                    integrate(request.kind == AnalysisKind::Area ? Function(area) : Function(y),
                              request.lower, request.upper);
                result.value =
                    request.kind == AnalysisKind::Area ? std::abs(integral.first) : integral.first;
                result.error = integral.second;
            } else {
                if (!(request.upper > request.lower))
                    throw std::runtime_error("Search needs lower < upper");
                std::vector<double> found;
                if (request.kind == AnalysisKind::Zeros ||
                    request.kind == AnalysisKind::Intersections)
                    found = roots(pair ? Function(difference) : Function(y), request.lower,
                                  request.upper);
                else {
                    const bool maximum = request.kind == AnalysisKind::Maximum;
                    auto objective = [&](double x) {
                        double v = y(x);
                        return maximum ? -v : v;
                    };
                    double step = (request.upper - request.lower) / scanIntervals;
                    double prev = objective(request.lower),
                           current = objective(request.lower + step);
                    for (int i = 1; i < scanIntervals; ++i) {
                        double next = objective(request.lower + (i + 1) * step);
                        if (std::isfinite(prev) && std::isfinite(current) && std::isfinite(next) &&
                            current < prev && current <= next) {
                            double x = golden(objective, request.lower + (i - 1) * step,
                                              request.lower + (i + 1) * step);
                            double value = objective(x), left = objective(x - step * .1),
                                   right = objective(x + step * .1);
                            if (std::isfinite(value) && std::isfinite(left) &&
                                std::isfinite(right) && value < left && value < right &&
                                std::abs(value) <= 100 * (1 + std::abs(left) + std::abs(right))) {
                                if (found.size() >= 64)
                                    throw std::runtime_error(
                                        "Too many extrema; narrow the interval");
                                found.push_back(x);
                            }
                        }
                        prev = current;
                        current = next;
                    }
                }
                for (double x : found)
                    if (auto point = coordinate(curve, x))
                        result.points.push_back(*point);
            }
        }
        result.ok = true;
        result.message = result.points.empty() && !result.value && result.table.empty()
                             ? "No isolated point found in this interval"
                             : "Ready";
    } catch (const std::exception &e) {
        result.message = e.what();
        result.points.clear();
        result.table.clear();
        result.value.reset();
    }
    result.evaluations = budget.used;
    return result;
}
} // namespace dentaku::graph
