#pragma once
#include "dentaku_config.hpp"
#include "math_editor.hpp"
#include "graph/graph.hpp"
#include "graph/surface.hpp"
#include <stdexcept>

namespace dentaku::ui {
inline double graphConstant(const std::string &text, AngleMode mode = AngleMode::Radians) {
    if (text.empty() || text.size() > config::graphExpressionLength)
        throw std::invalid_argument("Invalid parameter bound");
    MathEditor editor;
    editor.insert(text);
    auto value = graph::GraphEvalProgram(*editor.expression(), mode, "__constant").evaluate(0);
    if (!value)
        throw std::invalid_argument("Parameter bound must be a finite constant");
    return *value;
}
inline graph::GraphPlot
compileGraphDefinitions(const std::vector<graph::CurveDefinition> &definitions,
                        graph::Viewport view, CalculatorEngine *engine = nullptr,
                        AngleMode mode = AngleMode::Radians) {
    if (definitions.size() > config::graphFunctions)
        throw std::length_error("Too many graph functions");
    graph::GraphPlot candidate;
    candidate.setViewport(view);
    for (const auto &d : definitions) {
        if (d.first.empty() && d.second.empty())
            continue;
        if (d.mode == graph::CurveMode::Surface)
            throw std::invalid_argument("Choose all 3D surfaces or all 2D curves");
        if (d.first.empty() || d.first.size() > config::graphExpressionLength ||
            d.second.size() > config::graphExpressionLength)
            throw std::length_error("Invalid graph expression length");
        const auto variable = d.mode == graph::CurveMode::Cartesian    ? "x"
                              : d.mode == graph::CurveMode::Parametric ? "t"
                              : d.mode == graph::CurveMode::Sequence   ? "n"
                                                                       : "theta";
        MathEditor editor;
        editor.insert(d.first);
        graph::CurveProgram program{
            d.mode, graph::GraphEvalProgram(*editor.expression(), mode, variable, engine),
            std::nullopt};
        program.polarAngle = mode;
        if (d.mode != graph::CurveMode::Cartesian) {
            program.lower = graphConstant(d.lower, mode);
            program.upper = graphConstant(d.upper, mode);
        }
        if (d.mode == graph::CurveMode::Sequence &&
            (program.lower != std::floor(program.lower) ||
             program.upper != std::floor(program.upper) || program.lower > program.upper ||
             std::abs(program.lower) > 1000000 || std::abs(program.upper) > 1000000))
            throw std::invalid_argument(
                "Sequence bounds must be ordered integers within +/-1000000");
        if (d.mode == graph::CurveMode::Parametric) {
            MathEditor second;
            second.insert(d.second);
            program.second = graph::GraphEvalProgram(*second.expression(), mode, variable, engine);
        }
        candidate.add(std::move(program));
    }
    return candidate;
}
inline graph::SurfacePlot
compileGraphSurfaces(const std::vector<graph::CurveDefinition> &definitions, int width, int height,
                     CalculatorEngine *engine = nullptr, AngleMode mode = AngleMode::Radians) {
    graph::SurfacePlot candidate;
    candidate.dimensions(width, height);
    for (const auto &d : definitions) {
        if (d.first.empty())
            continue;
        if (d.mode != graph::CurveMode::Surface)
            throw std::invalid_argument("Choose all 3D surfaces or all 2D curves");
        if (d.first.size() > config::graphExpressionLength)
            throw std::length_error("3D expression length limit");
        MathEditor editor;
        editor.insert(d.first);
        candidate.add(graph::GraphEvalProgram(*editor.expression(), mode, "x", engine, "y"));
    }
    return candidate;
}
// Transactional replacement: the caller retains its current plot if any curve is invalid.
inline graph::GraphPlot compileGraphFunctions(const std::vector<std::string> &expressions,
                                              graph::Viewport view) {
    if (expressions.size() > config::graphFunctions)
        throw std::length_error("Too many graph functions");
    graph::GraphPlot candidate;
    candidate.setViewport(view);
    for (const auto &expression : expressions) {
        if (expression.empty())
            continue;
        if (expression.size() > config::graphExpressionLength)
            throw std::length_error("Graph expression length limit");
        MathEditor editor;
        editor.insert(expression);
        candidate.add(*editor.expression());
    }
    return candidate;
}
} // namespace dentaku::ui
