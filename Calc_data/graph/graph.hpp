#pragma once
#include "core/ast.hpp"
#include "core/evaluator.hpp"
#include "storage.hpp"
#include <cstddef>
#include <optional>
#include <string>
#include <vector>

class CalculatorEngine;

namespace dentaku::graph {
class GraphEvalProgram {
  public:
    explicit GraphEvalProgram(const AstNode &expression, AngleMode mode = AngleMode::Radians,
                              std::string variable = "x", CalculatorEngine *engine = nullptr,
                              std::string secondVariable = "");
    std::optional<double> evaluate(double x, double second = 0) const noexcept;

  private:
    enum class Op {
        Constant,
        X,
        Y,
        Negate,
        Add,
        Subtract,
        Multiply,
        Divide,
        Mod,
        Power,
        IntegerPower,
        Sin,
        Cos,
        Tan,
        Asin,
        Acos,
        Atan,
        Sqrt,
        Log,
        Ln,
        Abs,
        Exp,
        Erf,
        Sinh,
        Cosh,
        Tanh
    };
    struct Instruction {
        Op op;
        double value = 0;
    };
    std::vector<Instruction> code_;
    AngleMode mode_;
    std::string variable_;
    std::string secondVariable_;
    void compile(const AstNode &node, std::size_t depth);
};
struct Viewport {
    double xmin = -10, xmax = 10, ymin = -5, ymax = 5;
    int width = 320, height = 240;
    void validate() const;
    double pixelX(double x) const;
    double pixelY(double y) const;
    double worldX(double pixel) const;
    void zoom(double factor);
    void pan(double dx, double dy);
};
struct Segment {
    double x1, y1, x2, y2;
    std::size_t series;
};
std::optional<Segment> clipWorldSegment(const Viewport &view, double x1, double y1, double x2,
                                        double y2);
struct TracePoint {
    double x, y, px, py;
    double parameter = 0;
};
struct GraphFrame {
    struct Tick {
        double value, pixel;
        std::string text;
    };
    struct Label {
        int x, y;
        std::string text;
        bool horizontal;
    };
    std::vector<Segment> grid;
    std::vector<Segment> axes;
    std::vector<Segment> tickMarks;
    std::vector<Tick> xTicks, yTicks;
    std::vector<Label> labels;
    DrawingBuffer<Segment> curves;
};
enum class CurveMode { Cartesian, Parametric, Polar, Sequence, Surface };
struct CurveDefinition {
    CurveMode mode = CurveMode::Cartesian;
    std::string first, second;
    std::string lower = "0", upper = "2*pi";
};
struct CurveProgram {
    CurveMode mode;
    GraphEvalProgram first;
    std::optional<GraphEvalProgram> second;
    double lower = 0, upper = 6.283185307179586;
    AngleMode polarAngle = AngleMode::Radians;
    std::optional<TracePoint> point(double parameter, const Viewport &view) const;
};
class GraphPlot {
  public:
    std::size_t add(const AstNode &expression, AngleMode mode = AngleMode::Radians);
    std::size_t add(CurveProgram program);
    std::size_t size() const {
        return curves_.size();
    }
    std::vector<CurveProgram> programs() const;
    const CurveProgram &program(std::size_t index) const;
    void replace(std::size_t index, const AstNode &expression, AngleMode mode = AngleMode::Radians);
    void setViewport(Viewport view);
    const Viewport &viewport() const {
        return view_;
    }
    void zoom(double factor);
    void pan(double dx, double dy);
    void panDirection(int horizontal, int vertical, double fraction = 0.15);
    void autoscale();
    void resetView();
    // Owned by this plot; references remain valid until the next changed render.
    const GraphFrame &render();
    std::optional<TracePoint> trace(std::size_t series, double pixelX) const;
    std::size_t samplePasses() const {
        return passes_;
    }

  private:
    struct Curve {
        CurveProgram program;
        bool dirty = true;
        std::vector<Segment> lines;
    };
    Viewport view_;
    std::vector<Curve> curves_;
    std::size_t passes_ = 0;
    GraphFrame frame_;
    bool frameDirty_ = true;
    void invalidate();
    void sample(Curve &curve, std::size_t index);
};
} // namespace dentaku::graph
