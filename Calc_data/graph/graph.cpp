#include "graph.hpp"
#include "core/number/modulo.hpp"
#include "expression.hpp"
#include "core/angle_units.hpp"
#include "dentaku_config.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <limits>
#include <stdexcept>
#include <string>

namespace dentaku::graph {
namespace {
constexpr double pi = 3.14159265358979323846;
double tickStep(double span, int pixels, int spacing) {
    double raw = span / std::max(1.0, double(pixels - 1) / spacing);
    double scale = std::pow(10, std::floor(std::log10(raw)));
    if (!(scale > 0) || !std::isfinite(scale))
        return 0;
    double n = raw / scale;
    return (n <= 1 ? 1 : n <= 2 ? 2 : n <= 2.5 ? 2.5 : n <= 5 ? 5 : 10) * scale;
}
std::string tickText(double value, double step) {
    if (std::abs(value) < step * 1e-8)
        value = 0; // Avoid negative zero after panning.
    char text[48];
    int decimals = 0;
    double scaled = step;
    while (decimals < 8 && std::abs(scaled - std::round(scaled)) > 1e-8) {
        scaled *= 10;
        ++decimals;
    }
    if (step >= 1e-4 && step < 1e6 && std::abs(value) < 1e7)
        std::snprintf(text, sizeof(text), "%.*f", decimals, value);
    else {
        int digits = value == 0 ? 1
                                : std::clamp(int(std::floor(std::log10(std::abs(value))) -
                                                 std::floor(std::log10(step))) +
                                                 2,
                                             4, 17);
        std::snprintf(text, sizeof(text), "%.*g", digits, value);
    }
    return text;
}
std::vector<GraphFrame::Tick> ticks(double lo, double hi, double step, const Viewport &view,
                                    bool horizontal) {
    std::vector<GraphFrame::Tick> result;
    if (!(step > 0) || !std::isfinite(step) || !std::isfinite(lo / step))
        return result;
    double first = std::ceil(lo / step) * step;
    for (int i = 0; i < 32; ++i) {
        double value = first + i * step;
        if (!std::isfinite(value) || value > hi + step * 1e-9)
            break;
        if (std::abs(value) < step * 1e-8)
            value = 0;
        double pixel = horizontal ? view.pixelX(value) : view.pixelY(value);
        int extent = horizontal ? view.width : view.height;
        if (std::isfinite(pixel) && pixel >= -1e-7 && pixel <= extent - 1 + 1e-7)
            result.push_back(
                {value, std::clamp(pixel, 0.0, double(extent - 1)), tickText(value, step)});
        if (i && value == first + (i - 1) * step)
            break; // Floating-point resolution exhausted.
    }
    return result;
}
void axisLabels(GraphFrame &frame, const Viewport &view) {
    if (view.width < 56 || view.height < 20)
        return;
    // When zero is off screen, keep ticks and values on the nearest plot edge.
    double axisX = std::clamp(view.pixelX(0), 0.0, double(view.width - 1));
    double axisY = std::clamp(view.pixelY(0), 0.0, double(view.height - 1));
    auto place = [&](int x, int y, const std::string &text, bool horizontal) {
        int width = int(text.size()) * 6;
        if (width + 4 > view.width)
            return;
        x = std::clamp(x, 2, view.width - width - 2);
        y = std::clamp(y, 2, view.height - 10);
        for (const auto &label : frame.labels)
            if (x < label.x + int(label.text.size()) * 6 + 2 && x + width + 2 > label.x &&
                y < label.y + 10 && y + 10 > label.y)
                return;
        frame.labels.push_back({x, y, text, horizontal});
    };
    for (const auto &tick : frame.xTicks) {
        frame.tickMarks.push_back({tick.pixel, std::max(0.0, axisY - 2), tick.pixel,
                                   std::min(double(view.height - 1), axisY + 2), 0});
        int y =
            axisY + 12 < view.height ? int(std::lround(axisY)) + 4 : int(std::lround(axisY)) - 12;
        place(int(std::lround(tick.pixel)) - int(tick.text.size()) * 3, y, tick.text, true);
    }
    for (const auto &tick : frame.yTicks) {
        frame.tickMarks.push_back({std::max(0.0, axisX - 2), tick.pixel,
                                   std::min(double(view.width - 1), axisX + 2), tick.pixel, 0});
        if (tick.value == 0 && view.xmin <= 0 && view.xmax >= 0)
            continue;
        int width = int(tick.text.size()) * 6;
        int x = axisX + width + 6 < view.width ? int(std::lround(axisX)) + 4
                                               : int(std::lround(axisX)) - width - 4;
        place(x, int(std::lround(tick.pixel)) - 4, tick.text, false);
    }
}
}
GraphEvalProgram::GraphEvalProgram(const AstNode &expression, AngleMode mode, std::string variable,
                                   CalculatorEngine *engine, std::string secondVariable)
    : mode_(AngleMode::Radians), variable_(std::move(variable)),
      secondVariable_(std::move(secondVariable)) {
    CalculatorEngine native;
    auto adjusted = angleAdjustedAst(expression, mode);
    auto &calculator = engine ? *engine : native;
    // This AST already uses radians; a caller's calculation preference must not
    // apply the conversion a second time during CAS preparation.
    const auto saved = calculator.angleMode();
    calculator.setAngleMode(AngleMode::Radians);
    std::unique_ptr<AstNode> prepared;
    try {
        prepared = prepareGraphExpression(*adjusted, calculator);
    } catch (...) {
        calculator.setAngleMode(saved);
        throw;
    }
    calculator.setAngleMode(saved);
    compile(*prepared, 0);
}
void GraphEvalProgram::compile(const AstNode &node, std::size_t depth) {
    if (depth > 64 || code_.size() >= 1024)
        throw std::length_error("Graph expression limit exceeded");
    if (node.type == NodeType::Number) {
        code_.push_back({Op::Constant, node.numberValue.toDouble()});
        return;
    }
    if (node.type == NodeType::Variable) {
        if (node.text == variable_)
            code_.push_back({Op::X});
        else if (!secondVariable_.empty() && node.text == secondVariable_)
            code_.push_back({Op::Y});
        else if (node.text == "pi")
            code_.push_back({Op::Constant, pi});
        else if (node.text == "e")
            code_.push_back({Op::Constant, std::exp(1.0)});
        else
            throw std::invalid_argument("Unsupported graph variable: " + node.text);
        return;
    }
    if (node.type == NodeType::UnaryOperation) {
        if (!node.left || (node.text != "+" && node.text != "-"))
            throw std::invalid_argument("Invalid unary graph node");
        compile(*node.left, depth + 1);
        if (node.text == "-")
            code_.push_back({Op::Negate});
    } else if (node.type == NodeType::BinaryOperation) {
        if (!node.left || !node.right)
            throw std::invalid_argument("Missing graph operand");
        compile(*node.left, depth + 1);
        if (node.text == "^" && node.right->type == NodeType::Number) {
            const double exponent = node.right->numberValue.toDouble();
            if (std::isfinite(exponent) && std::floor(exponent) == exponent &&
                std::abs(exponent) <= 64) {
                code_.push_back({Op::IntegerPower, exponent});
                return;
            }
        }
        compile(*node.right, depth + 1);
        if (node.text == "+")
            code_.push_back({Op::Add});
        else if (node.text == "-")
            code_.push_back({Op::Subtract});
        else if (node.text == "*")
            code_.push_back({Op::Multiply});
        else if (node.text == "/")
            code_.push_back({Op::Divide});
        else if (node.text == "^")
            code_.push_back({Op::Power});
        else
            throw std::invalid_argument("Unsupported graph operator: " + node.text);
    } else {
        if (node.text == "mod") {
            if (node.arguments.size() != 2 || !node.arguments[0] || !node.arguments[1])
                throw std::invalid_argument("mod requires exactly two graph arguments");
            compile(*node.arguments[0], depth + 1);
            compile(*node.arguments[1], depth + 1);
            code_.push_back({Op::Mod});
            return;
        }
        if (node.arguments.size() != 1 || !node.arguments[0])
            throw std::invalid_argument("Graph function must have one argument");
        compile(*node.arguments[0], depth + 1);
        const std::pair<const char *, Op> functions[] = {
            {"sin", Op::Sin},   {"cos", Op::Cos},   {"tan", Op::Tan},   {"asin", Op::Asin},
            {"acos", Op::Acos}, {"atan", Op::Atan}, {"sqrt", Op::Sqrt}, {"log", Op::Log},
            {"ln", Op::Ln},     {"abs", Op::Abs},   {"exp", Op::Exp},   {"erf", Op::Erf},
            {"sinh", Op::Sinh}, {"cosh", Op::Cosh}, {"tanh", Op::Tanh}};
        for (const auto &function : functions)
            if (node.text == function.first) {
                code_.push_back({function.second});
                return;
            }
        throw std::invalid_argument("Unsupported graph function: " + node.text);
    }
    if (code_.size() > 1024)
        throw std::length_error("Graph instruction limit exceeded");
}
std::optional<double> GraphEvalProgram::evaluate(double x, double second) const noexcept {
    if (!std::isfinite(x) || !std::isfinite(second))
        return std::nullopt;
    // Every operand is written before it is read; clearing 8 KiB per sample was unnecessary.
    // Compilation limits AST depth to 64; postfix evaluation needs at most
    // one pending operand per ancestor, rather than an 8 KiB stack per point.
    std::array<double, 128> stack;
    std::size_t size = 0;
    double angle = mode_ == AngleMode::Degrees ? pi / 180.0 : 1.0;
    for (const auto &instruction : code_) {
        if (instruction.op == Op::X || instruction.op == Op::Y || instruction.op == Op::Constant) {
            if (size == stack.size())
                return std::nullopt;
            stack[size++] = instruction.op == Op::X   ? x
                            : instruction.op == Op::Y ? second
                                                      : instruction.value;
        } else {
            if (size == 0)
                return std::nullopt;
            double &a = stack[size - 1];
            if (instruction.op >= Op::Add && instruction.op <= Op::Power) {
                if (size < 2)
                    return std::nullopt;
                double b = a;
                --size;
                double &left = stack[size - 1];
                switch (instruction.op) {
                case Op::Add:
                    left += b;
                    break;
                case Op::Subtract:
                    left -= b;
                    break;
                case Op::Multiply:
                    left *= b;
                    break;
                case Op::Divide:
                    if (b == 0)
                        return std::nullopt;
                    left /= b;
                    break;
                case Op::Power:
                    left = std::pow(left, b);
                    break;
                case Op::Mod:
                    if (!std::isfinite(left) || !std::isfinite(b) || b == 0)
                        return std::nullopt;
                    left = dentaku::number::realModulo(left, b);
                    break;
                default:
                    break;
                }
            } else
                switch (instruction.op) {
                case Op::IntegerPower: {
                    int exponent = static_cast<int>(instruction.value);
                    if (a == 0 && exponent < 0)
                        return std::nullopt;
                    double base = exponent < 0 ? 1 / a : a, result = 1;
                    unsigned power = static_cast<unsigned>(std::abs(exponent));
                    while (power) {
                        if (power & 1)
                            result *= base;
                        power >>= 1;
                        if (power)
                            base *= base;
                    }
                    a = result;
                    break;
                }
                case Op::Negate:
                    a = -a;
                    break;
                case Op::Sin:
                    a = std::sin(a * angle);
                    break;
                case Op::Cos:
                    a = std::cos(a * angle);
                    break;
                case Op::Tan:
                    if (std::abs(std::cos(a * angle)) < 1e-12)
                        return std::nullopt;
                    a = std::tan(a * angle);
                    break;
                case Op::Asin:
                    a = std::asin(a) / angle;
                    break;
                case Op::Acos:
                    a = std::acos(a) / angle;
                    break;
                case Op::Atan:
                    a = std::atan(a) / angle;
                    break;
                case Op::Sqrt:
                    a = std::sqrt(a);
                    break;
                case Op::Log:
                    a = std::log10(a);
                    break;
                case Op::Ln:
                    a = std::log(a);
                    break;
                case Op::Abs:
                    a = std::abs(a);
                    break;
                case Op::Exp:
                    a = std::exp(a);
                    break;
                case Op::Erf:
                    a = std::erf(a);
                    break;
                case Op::Sinh:
                    a = std::sinh(a);
                    break;
                case Op::Cosh:
                    a = std::cosh(a);
                    break;
                case Op::Tanh:
                    a = std::tanh(a);
                    break;
                default:
                    return std::nullopt;
                }
        }
        if (!std::isfinite(stack[size - 1]))
            return std::nullopt;
    }
    return size == 1 ? std::optional<double>(stack[0]) : std::nullopt;
}
void Viewport::validate() const {
    if (width < 2 || height < 2 || width > 4096 || height > 4096 || !std::isfinite(xmin) ||
        !std::isfinite(xmax) || !std::isfinite(ymin) || !std::isfinite(ymax) || !(xmax > xmin) ||
        !(ymax > ymin) || !std::isfinite(xmax - xmin) || !std::isfinite(ymax - ymin))
        throw std::invalid_argument("Invalid graph viewport");
}
double Viewport::pixelX(double x) const {
    return (x - xmin) / (xmax - xmin) * (width - 1);
}
double Viewport::pixelY(double y) const {
    return (ymax - y) / (ymax - ymin) * (height - 1);
}
double Viewport::worldX(double pixel) const {
    return xmin + pixel / (width - 1) * (xmax - xmin);
}
void Viewport::zoom(double factor) {
    if (!(factor > 0) || !std::isfinite(factor))
        throw std::invalid_argument("Invalid zoom factor");
    auto next = *this;
    double cx = xmin + (xmax - xmin) / 2, cy = ymin + (ymax - ymin) / 2;
    double rx = (xmax - xmin) * factor / 2, ry = (ymax - ymin) * factor / 2;
    next.xmin = cx - rx;
    next.xmax = cx + rx;
    next.ymin = cy - ry;
    next.ymax = cy + ry;
    next.validate();
    *this = next;
}
void Viewport::pan(double dx, double dy) {
    auto next = *this;
    next.xmin += dx;
    next.xmax += dx;
    next.ymin += dy;
    next.ymax += dy;
    next.validate();
    *this = next;
}
std::optional<Segment> clipWorldSegment(const Viewport &view, double x1, double y1, double x2,
                                        double y2) {
    double ax = view.pixelX(x1), ay = view.pixelY(y1), bx = view.pixelX(x2), by = view.pixelY(y2);
    if (!std::isfinite(ax) || !std::isfinite(ay) || !std::isfinite(bx) || !std::isfinite(by))
        return std::nullopt;
    double lo = 0, hi = 1, dx = bx - ax, dy = by - ay;
    if (!std::isfinite(dx) || !std::isfinite(dy))
        return std::nullopt;
    auto clip = [&](double a, double d, double extent) {
        if (d == 0)
            return a >= 0 && a <= extent;
        double x = -a / d, y = (extent - a) / d;
        if (x > y)
            std::swap(x, y);
        lo = std::max(lo, x);
        hi = std::min(hi, y);
        return lo <= hi;
    };
    if (!clip(ax, dx, view.width - 1) || !clip(ay, dy, view.height - 1))
        return std::nullopt;
    return Segment{ax + lo * dx, ay + lo * dy, ax + hi * dx, ay + hi * dy, 0};
}
std::size_t GraphPlot::add(const AstNode &expression, AngleMode mode) {
    if (curves_.size() >= 8)
        throw std::length_error("At most eight graph curves");
    return add({CurveMode::Cartesian, GraphEvalProgram(expression, mode), std::nullopt});
}
std::size_t GraphPlot::add(CurveProgram program) {
    if (curves_.size() >= 8)
        throw std::length_error("At most eight graph curves");
    if (!std::isfinite(program.lower) || !std::isfinite(program.upper) ||
        (program.mode == CurveMode::Sequence ? program.upper < program.lower
                                             : !(program.upper > program.lower)) ||
        !std::isfinite(program.upper - program.lower))
        throw std::invalid_argument("Invalid parameter range");
    if (int(program.mode) < 0 || int(program.mode) > int(CurveMode::Sequence))
        throw std::invalid_argument("Invalid curve mode");
    if (program.mode == CurveMode::Parametric && !program.second)
        throw std::invalid_argument("Parametric curve needs x(t) and y(t)");
    curves_.push_back({std::move(program), true, {}});
    frameDirty_ = true;
    return curves_.size() - 1;
}
const CurveProgram &GraphPlot::program(std::size_t index) const {
    return curves_.at(index).program;
}
std::vector<CurveProgram> GraphPlot::programs() const {
    std::vector<CurveProgram> values;
    for (const auto &curve : curves_)
        values.push_back(curve.program);
    return values;
}
std::optional<TracePoint> CurveProgram::point(double parameter, const Viewport &view) const {
    if (mode == CurveMode::Sequence &&
        (parameter != std::floor(parameter) || parameter < lower || parameter > upper))
        return std::nullopt;
    auto value = first.evaluate(parameter);
    if (!value)
        return std::nullopt;
    double x = parameter, y = *value;
    if (mode == CurveMode::Parametric) {
        auto other = second ? second->evaluate(parameter) : std::nullopt;
        if (!other)
            return std::nullopt;
        x = *value;
        y = *other;
    } else if (mode == CurveMode::Polar) {
        const double angle = polarAngle == AngleMode::Degrees ? parameter * pi / 180 : parameter;
        x = *value * std::cos(angle);
        y = *value * std::sin(angle);
    }
    double px = view.pixelX(x), py = view.pixelY(y);
    if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(px) || !std::isfinite(py))
        return std::nullopt;
    return TracePoint{x, y, px, py, parameter};
}
void GraphPlot::replace(std::size_t index, const AstNode &expression, AngleMode mode) {
    curves_.at(index) = {
        {CurveMode::Cartesian, GraphEvalProgram(expression, mode), std::nullopt}, true, {}};
    frameDirty_ = true;
}
void GraphPlot::invalidate() {
    frameDirty_ = true;
    for (auto &curve : curves_)
        curve.dirty = true;
}
void GraphPlot::setViewport(Viewport view) {
    view.validate();
    if (view.xmin == view_.xmin && view.xmax == view_.xmax && view.ymin == view_.ymin &&
        view.ymax == view_.ymax && view.width == view_.width && view.height == view_.height)
        return;
    view_ = view;
    invalidate();
}
void GraphPlot::zoom(double factor) {
    view_.zoom(factor);
    invalidate();
}
void GraphPlot::pan(double dx, double dy) {
    if (dx == 0 && dy == 0)
        return;
    view_.pan(dx, dy);
    invalidate();
}
void GraphPlot::sample(Curve &curve, std::size_t index) {
    curve.lines.clear();
    const auto &program = curve.program;
    if (program.mode == CurveMode::Sequence) {
        const double lo = std::max(std::ceil(view_.xmin), program.lower),
                     hi = std::min(std::floor(view_.xmax), program.upper);
        const double step = std::max(1., std::ceil((hi - lo + 1) / config::graphSequencePoints));
        for (double n = lo; n <= hi; n += step) {
            auto point = program.point(n, view_);
            if (!point || point->px < 0 || point->px >= view_.width || point->py < 0 ||
                point->py >= view_.height)
                continue;
            curve.lines.push_back({std::max(0., point->px - 2), point->py,
                                   std::min(double(view_.width - 1), point->px + 2), point->py,
                                   index});
            curve.lines.push_back({point->px, std::max(0., point->py - 2), point->px,
                                   std::min(double(view_.height - 1), point->py + 2), index});
            if (n + step == n)
                break;
        }
        curve.dirty = false;
        ++passes_;
        return;
    }
    const int samples =
        program.mode == CurveMode::Cartesian ? view_.width - 1 : std::max(512, view_.width * 2);
    const double lower = program.mode == CurveMode::Cartesian ? view_.xmin : program.lower;
    const double upper = program.mode == CurveMode::Cartesian ? view_.xmax : program.upper;
    auto at = [&](double fraction) {
        return program.point(lower + fraction * (upper - lower), view_);
    };
    auto previous = at(0);
    for (int i = 1; i <= samples; ++i) {
        auto current = at(double(i) / samples), midpoint = at((i - .5) / samples);
        const double mx =
            previous && current && midpoint ? midpoint->px - (previous->px + current->px) / 2 : 0;
        const double my =
            previous && current && midpoint ? midpoint->py - (previous->py + current->py) / 2 : 0;
        if (previous && current && midpoint &&
            std::abs(current->px - previous->px) <= view_.width * 2 &&
            std::abs(current->py - previous->py) <= view_.height * 2 && mx * mx + my * my <= 64) {
            double lo = 0, hi = 1;
            double dx = current->px - previous->px, dy = current->py - previous->py;
            auto clip = [&](double start, double delta, double max) {
                if (delta == 0)
                    return start >= 0 && start <= max;
                double a = -start / delta, b = (max - start) / delta;
                if (a > b)
                    std::swap(a, b);
                lo = std::max(lo, a);
                hi = std::min(hi, b);
                return lo <= hi;
            };
            if (clip(previous->px, dx, view_.width - 1) && clip(previous->py, dy, view_.height - 1))
                curve.lines.push_back({previous->px + lo * dx, previous->py + lo * dy,
                                       previous->px + hi * dx, previous->py + hi * dy, index});
        }
        previous = current;
    }
    curve.dirty = false;
    ++passes_;
}
const GraphFrame &GraphPlot::render() {
    if (!frameDirty_)
        return frame_;
    auto &frame = frame_;
    frame.grid.clear();
    frame.axes.clear();
    frame.tickMarks.clear();
    frame.labels.clear();
    frame.curves.clear();
    frame.xTicks = ticks(view_.xmin, view_.xmax, tickStep(view_.xmax - view_.xmin, view_.width, 52),
                         view_, true);
    frame.yTicks = ticks(view_.ymin, view_.ymax,
                         tickStep(view_.ymax - view_.ymin, view_.height, 30), view_, false);
    for (const auto &tick : frame.xTicks)
        frame.grid.push_back({tick.pixel, 0, tick.pixel, double(view_.height - 1), 0});
    for (const auto &tick : frame.yTicks)
        frame.grid.push_back({0, tick.pixel, double(view_.width - 1), tick.pixel, 0});
    if (view_.xmin <= 0 && view_.xmax >= 0)
        frame.axes.push_back({view_.pixelX(0), 0, view_.pixelX(0), double(view_.height - 1), 0});
    if (view_.ymin <= 0 && view_.ymax >= 0)
        frame.axes.push_back({0, view_.pixelY(0), double(view_.width - 1), view_.pixelY(0), 0});
    axisLabels(frame, view_);
    for (std::size_t i = 0; i < curves_.size(); ++i) {
        if (curves_[i].dirty)
            sample(curves_[i], i);
        frame.curves.insert(frame.curves.end(), curves_[i].lines.begin(), curves_[i].lines.end());
    }
    frameDirty_ = false;
    return frame;
}
void GraphPlot::resetView() {
    Viewport initial;
    initial.width = view_.width;
    initial.height = view_.height;
    setViewport(initial);
}
std::optional<TracePoint> GraphPlot::trace(std::size_t series, double pixel) const {
    if (series >= curves_.size() || !std::isfinite(pixel) || pixel < 0 || pixel > view_.width - 1)
        return std::nullopt;
    const auto &program = curves_[series].program;
    const double parameter =
        program.mode == CurveMode::Cartesian ? view_.worldX(pixel)
        : program.mode == CurveMode::Sequence
            ? std::clamp(std::round(view_.worldX(pixel)), program.lower, program.upper)
            : program.lower + pixel / (view_.width - 1) * (program.upper - program.lower);
    return program.point(parameter, view_);
}
void GraphPlot::autoscale() {
    std::vector<double> xs, ys;
    bool fitX = false;
    for (const auto &curve : curves_) {
        const auto &p = curve.program;
        fitX = fitX || p.mode != CurveMode::Cartesian;
        for (int i = 0; i < 512; ++i) {
            const double u = p.mode == CurveMode::Cartesian
                                 ? view_.worldX(double(i) / 511 * (view_.width - 1))
                             : p.mode == CurveMode::Sequence
                                 ? p.lower + std::floor(double(i) / 511 * (p.upper - p.lower))
                                 : p.lower + double(i) / 511 * (p.upper - p.lower);
            if (auto point = p.point(u, view_)) {
                xs.push_back(point->x);
                ys.push_back(point->y);
            }
        }
    }
    if (ys.empty())
        return;
    auto bounds = [](std::vector<double> &values, double &low, double &high) {
        std::sort(values.begin(), values.end());
        double a = values[values.size() / 50], b = values[values.size() - 1 - values.size() / 50];
        double pad = a == b ? std::max(1.0, std::abs(a) * .1) : (b - a) * .1;
        low = a - pad;
        high = b + pad;
    };
    auto view = view_;
    bounds(ys, view.ymin, view.ymax);
    if (fitX)
        bounds(xs, view.xmin, view.xmax);
    setViewport(view);
}
} // namespace dentaku::graph

void dentaku::graph::GraphPlot::panDirection(int horizontal, int vertical, double fraction) {
    if (!std::isfinite(fraction) || fraction <= 0 || fraction > 1 || horizontal < -1 ||
        horizontal > 1 || vertical < -1 || vertical > 1)
        throw std::invalid_argument("Invalid graph direction or pan fraction");
    pan((view_.xmax - view_.xmin) * fraction * horizontal,
        (view_.ymax - view_.ymin) * fraction * vertical);
}
