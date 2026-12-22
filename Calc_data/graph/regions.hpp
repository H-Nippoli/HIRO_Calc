#pragma once
#include "analysis.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <vector>

namespace dentaku::graph {
struct RegionStrip {
    std::size_t lowerCurve = 0, upperCurve = 0;
    double left = 0, right = 0;
};
struct Region {
    std::size_t lowerCurve = 0, upperCurve = 0; // pair at the tap, for compatibility
    double left = 0, right = 0, area = 0;
    std::vector<RegionStrip> strips;
};

// Pick the bounded connected face containing a Cartesian tap. All discovery
// is bounded by eight curves and the graph analyzer's fixed root/integration budgets.
inline std::optional<Region> pickRegion(const GraphPlot &plot, double x, double y) {
    const auto &view = plot.viewport();
    const auto programs = plot.programs();
    if (!std::isfinite(x) || !std::isfinite(y) || x < view.xmin || x > view.xmax || y < view.ymin ||
        y > view.ymax || programs.size() < 2 || programs.size() > 8)
        return {};
    for (const auto &p : programs)
        if (p.mode != CurveMode::Cartesian)
            return {};
    std::size_t used = 0;
    std::vector<double> events{view.xmin, view.xmax};
    for (std::size_t a = 0; a < programs.size(); ++a)
        for (std::size_t b = a + 1; b < programs.size(); ++b) {
            AnalysisRequest req;
            req.kind = AnalysisKind::Intersections;
            req.first = a;
            req.second = b;
            req.lower = view.xmin;
            req.upper = view.xmax;
            req.evaluationLimit = 8192;
            auto r = analyze(programs, view, req);
            used += r.evaluations;
            if (!r.ok || used > 65536)
                return {};
            if (r.ok)
                for (auto &p : r.points)
                    if (std::isfinite(p.x) && p.x > view.xmin && p.x < view.xmax)
                        events.push_back(p.x);
        }
    if (events.size() > 128)
        return {};
    std::sort(events.begin(), events.end());
    events.erase(std::unique(events.begin(), events.end(),
                             [](double a, double b) {
                                 return std::abs(a - b) <
                                        1e-9 * (1 + std::max(std::abs(a), std::abs(b)));
                             }),
                 events.end());
    struct Band {
        std::size_t lo, hi;
        double yl, yh;
    };
    std::vector<std::vector<Band>> slabs;
    for (std::size_t s = 1; s < events.size(); ++s) {
        double l = events[s - 1], r = events[s];
        if (!(r > l))
            continue;
        double m = (l + r) / 2;
        std::vector<std::pair<double, std::size_t>> ys;
        for (std::size_t i = 0; i < programs.size(); ++i) {
            auto v = programs[i].first.evaluate(m);
            if (!v || !std::isfinite(*v))
                continue;
            ys.push_back({*v, i});
        }
        std::sort(ys.begin(), ys.end());
        std::vector<Band> bands;
        for (std::size_t j = 1; j < ys.size(); ++j)
            if (ys[j].first > ys[j - 1].first)
                bands.push_back({ys[j - 1].second, ys[j].second, ys[j - 1].first, ys[j].first});
        slabs.push_back(std::move(bands));
    }
    if (slabs.empty())
        return {};
    std::size_t start = slabs.size();
    Band chosen{};
    for (std::size_t s = 0; s < slabs.size(); ++s) {
        double l = events[s], r = events[s + 1];
        if (x < l || x > r)
            continue;
        double m = std::clamp(x, l + 1e-12 * (r - l), r - 1e-12 * (r - l));
        for (const auto &b : slabs[s]) {
            auto a = programs[b.lo].first.evaluate(m), c = programs[b.hi].first.evaluate(m);
            if (a && c && *a < y && y < *c) {
                start = s;
                chosen = {b.lo, b.hi, *a, *c};
                break;
            }
        }
        if (start != slabs.size())
            break;
    }
    if (start == slabs.size())
        return {};
    std::vector<std::optional<Band>> path(slabs.size());
    path[start] = chosen;
    auto continueSide = [&](int dir) -> bool {
        std::size_t s = start;
        Band cur = chosen;
        while (true) {
            if ((dir < 0 && s == 0) || (dir > 0 && s + 1 >= slabs.size()))
                return false;
            std::size_t ns = dir < 0 ? s - 1 : s + 1;
            double edge = dir < 0 ? events[s] : events[s + 1];
            auto eval = [&](const Band &b) {
                auto a = programs[b.lo].first.evaluate(edge),
                     c = programs[b.hi].first.evaluate(edge);
                if (!a || !c)
                    return std::pair<double, double>{NAN, NAN};
                return std::pair<double, double>{*a, *c};
            };
            auto cr = eval(cur);
            std::vector<Band> linked;
            for (auto b : slabs[ns]) {
                auto nr = eval(b);
                double overlap = std::min(cr.second, nr.second) - std::max(cr.first, nr.first);
                if (std::isfinite(overlap) &&
                    overlap > 1e-8 * (1 + std::abs(cr.first) + std::abs(cr.second)))
                    linked.push_back(b);
            }
            if (linked.empty())
                return std::isfinite(cr.first) && std::isfinite(cr.second) &&
                       std::abs(cr.second - cr.first) <=
                           1e-7 * (1 + std::abs(cr.first) + std::abs(cr.second));
            if (linked.size() != 1)
                return false;
            if (path[ns])
                return false;
            path[ns] = linked[0];
            s = ns;
            cur = linked[0];
        }
    };
    bool leftClosed = continueSide(-1), rightClosed = continueSide(1);
    if (!leftClosed || !rightClosed)
        return {};
    Region out;
    out.lowerCurve = chosen.lo;
    out.upperCurve = chosen.hi;
    out.left = view.xmax;
    out.right = view.xmin;
    for (std::size_t s = 0; s < path.size(); ++s)
        if (path[s]) {
            RegionStrip st{path[s]->lo, path[s]->hi, events[s], events[s + 1]};
            out.left = std::min(out.left, st.left);
            out.right = std::max(out.right, st.right);
            if (!out.strips.empty() && out.strips.back().lowerCurve == st.lowerCurve &&
                out.strips.back().upperCurve == st.upperCurve &&
                std::abs(out.strips.back().right - st.left) < 1e-8)
                out.strips.back().right = st.right;
            else
                out.strips.push_back(st);
        }
    // Both sides must terminate at curve intersections, never viewport edges.
    if (out.left <= view.xmin + 1e-9 * (1 + std::abs(view.xmin)) ||
        out.right >= view.xmax - 1e-9 * (1 + std::abs(view.xmax)))
        return {};
    for (const auto &st : out.strips) {
        AnalysisRequest req;
        req.kind = AnalysisKind::Area;
        req.first = st.lowerCurve;
        req.second = st.upperCurve;
        req.lower = st.left;
        req.upper = st.right;
        if (used >= 131072)
            return {};
        req.evaluationLimit = std::min<std::size_t>(8192, 131072 - used);
        auto a = analyze(programs, view, req);
        used += a.evaluations;
        if (!a.ok || !a.value || !std::isfinite(*a.value))
            return {};
        out.area += *a.value;
    }
    if (!std::isfinite(out.area) || out.area <= 0)
        return {};
    return out;
}
}
