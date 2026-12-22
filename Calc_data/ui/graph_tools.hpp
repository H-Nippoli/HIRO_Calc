#pragma once
#include "graph_configuration.hpp"
#include "calculator_shell.hpp"
#include "control_style.hpp"
#include "graph/analysis.hpp"
#include <cstdio>

namespace dentaku::ui {
enum class GraphToolAction { None, Changed, Run, Close, Trace };
class GraphTools {
  public:
    enum class Page { Menu, Number, Results };
    bool open = false, busy = false;
    std::size_t first = 0, second = 1, selected = 0, page = 0;
    graph::AnalysisKind kind = graph::AnalysisKind::Zeros;
    graph::AnalysisResult result;
    std::array<std::string, 4> fields{{"-10", "10", "0", "1"}};
    void begin(const graph::GraphPlot &plot, std::size_t traceCurve, double parameter) {
        open = true;
        screen_ = Page::Menu;
        page = 0;
        first = plot.size() ? std::min(traceCurve, plot.size() - 1) : 0;
        second = plot.size() > 1 ? (first + 1) % plot.size() : first;
        const auto &v = plot.viewport();
        fields[0] = number(v.xmin);
        fields[1] = number(v.xmax);
        fields[2] = number(parameter);
        if (plot.size() && plot.program(first).mode != graph::CurveMode::Cartesian) {
            fields[0] = number(plot.program(first).lower);
            fields[1] = number(plot.program(first).upper);
        }
        fields[3] = number((graphConstant(fields[1]) - graphConstant(fields[0])) / 20);
    }
    graph::AnalysisRequest request() const {
        graph::AnalysisRequest r;
        r.kind = kind;
        r.first = first;
        r.second = second;
        r.lower = graphConstant(fields[0]);
        r.upper = graphConstant(fields[1]);
        r.at = graphConstant(fields[2]);
        r.step = graphConstant(fields[3]);
        r.evaluationLimit = config::graphAnalysisEvaluations;
        r.tableLimit = config::graphTableRows;
        return r;
    }
    void finish(graph::AnalysisKind operation, graph::AnalysisResult value) {
        busy = false;
        kind = operation;
        result = std::move(value);
        screen_ = Page::Results;
        page = 0;
    }
    void move(int delta) {
        if (screen_ == Page::Results)
            page = std::size_t(std::max(0, int(page) + delta));
        else
            selected = std::size_t(std::clamp(int(selected) + delta, 0, 7));
    }
    GraphToolAction activate() {
        if (busy)
            return GraphToolAction::None;
        if (screen_ == Page::Number) {
            screen_ = Page::Menu;
            return GraphToolAction::Changed;
        }
        if (screen_ == Page::Results)
            return GraphToolAction::Close;
        kind = static_cast<graph::AnalysisKind>(selected);
        return GraphToolAction::Run;
    }
    void numberText(const std::string &text) {
        if (screen_ != Page::Number)
            return;
        if (fields[field_].size() + text.size() > 32)
            throw std::length_error("Numeric field length limit");
        for (char c : text)
            if (std::string("0123456789.eE+-*/()pi").find(c) == std::string::npos)
                throw std::invalid_argument("Use a numeric constant");
        fields[field_] += text;
    }
    void erase() {
        if (screen_ == Page::Number && !fields[field_].empty())
            fields[field_].pop_back();
    }
    void clear() {
        if (screen_ == Page::Number)
            fields[field_].clear();
    }
    GraphToolAction touch(int x, int y, const ShellGeometry &g, std::size_t curves) {
        if (x < 6 || x >= g.width - 6 || y < g.top)
            return GraphToolAction::None;
        const int bottom = actionBarTop(g);
        if (busy)
            return backControl(g).contains(x, y) ? GraphToolAction::Close : GraphToolAction::None;
        if (screen_ == Page::Number) {
            if (backControl(g).contains(x, y)) {
                screen_ = Page::Menu;
                return GraphToolAction::Changed;
            }
            const int rh = (bottom - g.top - 38) / 4;
            if (y >= g.top + 36 && y < g.top + 36 + 4 * rh) {
                int key = (y - g.top - 36) / rh * 4 + (x - 6) * 4 / (g.width - 12);
                if (key == 14)
                    erase();
                else if (key == 15)
                    clear();
                else
                    numberText(numberKeys()[key]);
                return GraphToolAction::Changed;
            }
            return GraphToolAction::None;
        }
        if (screen_ == Page::Results) {
            if (backControl(g).contains(x, y))
                return GraphToolAction::Close;
            const auto pages = resultPageCount(g);
            page = std::min(page, pages - 1);
            if (previousControl(g).contains(x, y) && page > 0) {
                move(-1);
                return GraphToolAction::Changed;
            }
            if (nextControl(g).contains(x, y) && page + 1 < pages) {
                move(1);
                return GraphToolAction::Changed;
            }
            if (y >= bottom && y < bottom + 22 && x >= 64 && x < g.width - 112) {
                screen_ = Page::Menu;
                page = 0;
                return GraphToolAction::Changed;
            }
            return GraphToolAction::None;
        }
        if (backControl(g).contains(x, y))
            return GraphToolAction::Close;
        if (y < g.top + 22) {
            int index = (x - 6) * 3 / (g.width - 12);
            if (curves && index == 0)
                first = (first + 1) % curves;
            else if (curves && index == 1)
                second = (second + 1) % curves;
            else if (index == 2)
                return GraphToolAction::Trace;
            return GraphToolAction::Changed;
        }
        if (y >= g.top + 24 && y < g.top + 68) {
            field_ = (y >= g.top + 46 ? 2 : 0) + (x >= g.width / 2 ? 1 : 0);
            screen_ = Page::Number;
            return GraphToolAction::Changed;
        }
        if (y >= bottom)
            return GraphToolAction::None;
        const int row = (bottom - g.top - 72) / 4;
        if (!busy && y >= g.top + 70 && y < g.top + 70 + 4 * row) {
            selected = std::size_t((y - g.top - 70) / row * 2 + (x >= g.width / 2 ? 1 : 0));
            kind = static_cast<graph::AnalysisKind>(selected);
            return GraphToolAction::Run;
        }
        return GraphToolAction::None;
    }
    template <class Canvas>
    void paint(Canvas &c, const CalculatorShell &shell,
               const std::vector<graph::CurveProgram> &programs) {
        const auto &g = shell.geometry;
        const auto p = shell.colors();
        c.fillScreen(p.background);
        const int bottom = actionBarTop(g);
        auto button = [&](int x, int y, int w, int h, const std::string &text, bool active = false,
                          bool enabled = true) {
            c.fillRoundRect(x, y, w, h, 3, active ? p.selection : p.panel);
            c.label(x + 4, y + (h - 8) / 2, text.substr(0, std::size_t(std::max(0, (w - 8) / 6))),
                    !enabled ? p.disabled
                    : active ? p.accent
                             : p.text);
        };
        if (screen_ == Page::Number) {
            button(6, g.top, g.width - 12, 30, fieldNames()[field_] + fields[field_], true);
            const int rh = (bottom - g.top - 38) / 4;
            for (int i = 0; i < 16; ++i)
                button(6 + i % 4 * (g.width - 12) / 4, g.top + 36 + i / 4 * rh,
                       (g.width - 12) / 4 - 2, rh - 2, numberKeys()[i]);
            paintBackControl(c, g, p);
            return;
        }
        if (screen_ == Page::Results) {
            std::size_t resultPages = 1;
            button(6, g.top, g.width - 12, 22,
                   std::string(titles()[int(kind)]) + (result.ok ? "" : " ERROR"), true);
            c.clip(6, g.top + 24, g.width - 12, bottom - g.top - 26);
            int y = g.top + 28;
            if (!result.ok || (result.points.empty() && !result.value && result.table.empty())) {
                const auto &text = result.message;
                const int chars = (g.width - 16) / 6;
                for (std::size_t i = 0; i < text.size(); i += chars) {
                    c.label(8, y, text.substr(i, chars), result.ok ? p.muted : p.danger);
                    y += 14;
                }
            } else if (kind == graph::AnalysisKind::Table) {
                const std::size_t rows = std::size_t(std::max(1, (bottom - g.top - 44) / 15));
                const std::size_t pages = (result.table.size() + rows - 1) / rows;
                resultPages = pages;
                page = std::min(page, pages - 1);
                const bool cartesian = programs[first].mode == graph::CurveMode::Cartesian;
                c.label(8, y, cartesian ? "x          A:y         B:y" : "u          x           y",
                        p.accent);
                y += 15;
                for (std::size_t i = page * rows;
                     i < std::min(result.table.size(), (page + 1) * rows); ++i) {
                    const auto &row = result.table[i];
                    const auto &a = row.points[first];
                    // Avoid copying a disengaged optional (RISC-V GCC false positive).
                    const auto *b = second < row.points.size() && row.points[second]
                                        ? &*row.points[second]
                                        : nullptr;
                    c.label(8, y, number(row.parameter), p.text);
                    c.label(g.width / 3, y, a ? number(cartesian ? a->y : a->x) : "undef", p.text);
                    c.label(g.width * 2 / 3, y,
                            cartesian ? (b ? number(b->y) : "--") : (a ? number(a->y) : "undef"),
                            p.text);
                    y += 15;
                }
            } else if (result.value || result.verticalTangent) {
                c.label(8, y,
                        result.verticalTangent ? "Vertical tangent: x = constant"
                                               : "value = " + number(*result.value, 10),
                        p.positive);
                y += 18;
                if (kind == graph::AnalysisKind::Tangent && !result.points.empty()) {
                    const auto &point = result.points[0];
                    c.label(8, y, "x=" + number(point.x) + "  y=" + number(point.y), p.text);
                    y += 18;
                    c.label(8, y,
                            result.verticalTangent ? "dy/dx: undefined (vertical)"
                                                   : "y = m*(x-x0)+y0",
                            p.accent);
                    y += 18;
                } else {
                    c.label(8, y, "estimated error=" + number(result.error), p.muted);
                    y += 18;
                }
                c.label(8, y, "BACK: see graph overlay", p.muted);
            } else {
                const std::size_t rows = std::size_t(std::max(1, (bottom - g.top - 28) / 17));
                const std::size_t pages = (result.points.size() + rows - 1) / rows;
                resultPages = pages;
                page = std::min(page, pages - 1);
                for (std::size_t i = page * rows;
                     i < std::min(result.points.size(), (page + 1) * rows); ++i) {
                    const auto &point = result.points[i];
                    c.label(8, y,
                            std::to_string(i + 1) + " x=" + number(point.x) +
                                " y=" + number(point.y),
                            p.text);
                    y += 17;
                }
            }
            c.resetClip();
            paintBackControl(c, g, p);
            paintButton(c, {g.width - 208, bottom, 90, 22}, "TOOLS", p, true, true);
            paintPageControls(c, g, p, unsigned(page), unsigned(resultPages));
            return;
        }
        const int width = (g.width - 12) / 3;
        button(6, g.top, width - 2, 22, "A:G" + std::to_string(first + 1));
        button(6 + width, g.top, width - 2, 22, "B:G" + std::to_string(second + 1));
        button(6 + width * 2, g.top, width - 2, 22, "TRACE");
        for (int i = 0; i < 4; ++i)
            button(6 + i % 2 * (g.width - 12) / 2, g.top + 24 + i / 2 * 22, (g.width - 12) / 2 - 2,
                   20, fieldNames()[i] + fields[i]);
        const int rh = (bottom - g.top - 72) / 4;
        for (int i = 0; i < 8; ++i)
            button(6 + i % 2 * (g.width - 12) / 2, g.top + 70 + i / 2 * rh, (g.width - 12) / 2 - 2,
                   rh - 2, titles()[i], selected == std::size_t(i));
        paintBackControl(c, g, p);
    }
    static std::string number(double value, int digits = 6) {
        char text[48];
        std::snprintf(text, sizeof(text), "%.*g", digits, value);
        return text;
    }

  private:
    std::size_t resultPageCount(const ShellGeometry &g) const {
        if (kind == graph::AnalysisKind::Table) {
            const auto rows = std::size_t(std::max(1, (actionBarTop(g) - g.top - 44) / 15));
            return std::max<std::size_t>(1, (result.table.size() + rows - 1) / rows);
        }
        if (result.value || result.verticalTangent || result.points.empty())
            return 1;
        const auto rows = std::size_t(std::max(1, (actionBarTop(g) - g.top - 28) / 17));
        return std::max<std::size_t>(1, (result.points.size() + rows - 1) / rows);
    }
    Page screen_ = Page::Menu;
    std::size_t field_ = 0;
    static const std::array<std::string, 4> &fieldNames() {
        static const std::array<std::string, 4> names{{"a=", "b=", "at=", "step="}};
        return names;
    }
    static const std::array<const char *, 8> &titles() {
        static const std::array<const char *, 8> names{
            {"ZEROS", "CROSS", "MAX", "MIN", "TANGENT", "INTEGRAL", "AREA", "TABLE"}};
        return names;
    }
    static const std::array<const char *, 16> &numberKeys() {
        static const std::array<const char *, 16> keys{
            {"7", "8", "9", "/", "4", "5", "6", "*", "1", "2", "3", "-", "0", ".", "DEL", "CLR"}};
        return keys;
    }
};
} // namespace dentaku::ui
