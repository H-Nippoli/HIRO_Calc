#pragma once
#include "graph.hpp"
#include <functional>

namespace dentaku::graph {
enum class AnalysisKind { Zeros, Intersections, Maximum, Minimum, Tangent, Integral, Area, Table };
struct AnalysisRequest {
    AnalysisKind kind = AnalysisKind::Zeros;
    std::size_t first = 0, second = 1;
    double lower = -10, upper = 10, at = 0, step = 1;
    std::size_t evaluationLimit = 32768, tableLimit = 128;
};
struct TableRow {
    double parameter;
    std::vector<std::optional<TracePoint>> points;
};
struct AnalysisResult {
    bool ok = false;
    bool verticalTangent = false;
    std::string message;
    std::vector<TracePoint> points;
    std::vector<TableRow> table;
    std::optional<double> value;
    double error = 0;
    std::size_t evaluations = 0;
};
// Immutable programs are copied to the CAS worker; the UI owns the mutable plot/cache.
AnalysisResult analyze(const std::vector<CurveProgram> &programs, const Viewport &view,
                       const AnalysisRequest &request);
} // namespace dentaku::graph
