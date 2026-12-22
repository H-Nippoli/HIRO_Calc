#pragma once
#include "calculator_shell.hpp"
#include "math_layout.hpp"
#include "math_viewport.hpp"
#include "core/scientific/units.hpp"
#include "core/scientific/units_catalog.hpp"
#include "core/memory/named_memory.hpp"
#include "history_references.hpp"
#include <memory>
#include <optional>
#include <vector>

namespace dentaku::ui {
// A separate app state: Calc/Advanced editors and their answers are untouched.
class UnitsApp {
  public:
    MathEditor editor;
    std::optional<units::Quantity> answer;
    MathViewport inputView, resultView;
    MathDrag inputDrag, resultDrag;
    units::Catalog catalog;
    bool browsing = false;
    unsigned category = 0, page = 0;
    std::string catalogStatus = "Built-in units";
    UnitsApp() {
        editor.configure(768, true);
    }
    void setNamedMemoryNames(std::shared_ptr<const std::vector<std::string>> names) noexcept {
        namedMemoryNames_ = std::move(names);
        editor.setNamedMemoryNames(namedMemoryNames_);
    }
    void setNamedMemoryNames(std::vector<std::string> names) {
        setNamedMemoryNames(std::make_shared<const std::vector<std::string>>(std::move(names)));
    }
    static ShellGeometry expressionGeometry(ShellGeometry g) {
        g.top = ShellGeometry::contentTop + 24;
        g.footer += 28;
        return g;
    }
    static int catalogTop() {
        return ShellGeometry::contentTop + 50;
    }
    static unsigned rows(const ShellGeometry &g) {
        return unsigned(std::max(1, (actionBarTop(g) - catalogTop()) / 26));
    }
    std::size_t categorySize() const {
        std::size_t count = 0;
        for (std::size_t i = 0; i < catalog.size(); ++i)
            if (unsigned(catalog.entry(i).category) == category)
                ++count;
        return count;
    }
    unsigned pages(const ShellGeometry &g) const {
        return std::max(1u, unsigned((categorySize() + rows(g) - 1) / rows(g)));
    }
    units::UnitDefinition categoryEntry(std::size_t index) const {
        for (std::size_t i = 0; i < catalog.size(); ++i) {
            auto entry = catalog.entry(i);
            if (unsigned(entry.category) == category) {
                if (!index)
                    return entry;
                --index;
            }
        }
        throw std::out_of_range("Unit catalog entry");
    }
    void loadCatalog(const std::string &json) {
        catalog.loadJson(json);
        page = 0;
        catalogStatus = "SD units loaded";
    }
    static std::string display(std::string text) {
        for (std::size_t i = 0; (i = text.find("ohm", i)) != std::string::npos; ++i)
            text.replace(i, 3, 1, char(234));
        return text;
    }
    std::string source() const {
        return editor.sourceText();
    }
    std::string result(bool engineering = false) const {
        return answer ? units::format(*answer, engineering) : "";
    }
    std::string historyResult() const {
        return answer ? units::source(*answer) : "";
    }
    void restore(const std::string &input, const std::string &result) {
        load(input);
        answer = units::evaluate(*Parser(tokenize(result, true), 32).parse());
    }
    void load(const std::string &text) {
        const auto ascii = literalInput(text);
        if (ascii.size() > 384)
            throw std::length_error("Units expression limit: 384 characters");
        MathEditor candidate;
        candidate.configure(768, true);
        candidate.setNamedMemoryNames(namedMemoryNames_);
        candidate.insertLiteral(ascii);
        editor = std::move(candidate);
        answer.reset();
        inputView = {};
        resultView = {};
        follow_ = true;
    }
    void append(const std::string &text) {
        const auto ascii = literalInput(text);
        MathEditor candidate(editor);
        candidate.insertLiteral(ascii);
        commit(std::move(candidate));
    }
    void key(Key key) {
        MathEditor candidate(editor);
        candidate.key(key);
        commit(std::move(candidate));
    }
    void function(const std::string &name, std::size_t slots = 0) {
        MathEditor candidate(editor);
        if (!candidate.insertFunction(name, slots))
            throw std::invalid_argument("Unknown function template");
        commit(std::move(candidate));
    }
    void calculate(const CalculatorShell *shell = nullptr,
                   const memory::NamedMemory *namedMemory = nullptr) {
        answer.reset();
        auto ast = editor.expression();
        normalizeUnitNames(*ast);
        auto resolved = shell ? resolveHistoryReferences(
                                    *ast, shell->historySize(),
                                    [shell](std::size_t i) { return shell->historyEntry(i); }, true)
                                    .expression
                              : cloneAst(*ast);
        if (namedMemory) {
            std::vector<std::string> protectedUnits;
            static constexpr const char *prefixes[] = {"p", "n", "u", "m", "k", "M", "G"};
            protectedUnits.reserve(catalog.size() * 8);
            for (std::size_t i = 0; i < catalog.size(); ++i) {
                const auto unit = catalog.entry(i);
                const std::string symbol(unit.symbol);
                protectedUnits.push_back(symbol);
                if (unit.prefixable)
                    for (const auto *prefix : prefixes)
                        protectedUnits.push_back(std::string(prefix) + symbol);
            }
            resolved = namedMemory->resolve(*resolved, std::move(protectedUnits));
        }
        auto result = units::evaluate(*resolved, &catalog);
        editor.load(*ast);
        answer = result;
        resultView = {};
        follow_ = true;
    }
    void cancelTouch() {
        inputDrag.end();
        resultDrag.end();
    }
    bool release(MathRenderer &renderer, const ShellGeometry &g) {
        if (browsing) {
            cancelTouch();
            return false;
        }
        const auto geometry = expressionGeometry(g);
        bool changed = false;
        if (inputDrag.active && !inputDrag.moved) {
            auto stop = renderer.hitTest(inputDrag.startX - 16 + inputView.x,
                                         inputDrag.startY - geometry.top - 26 + inputView.y);
            if (stop)
                changed = editor.select(stop->row, stop->offset);
            follow_ = true;
        }
        cancelTouch();
        return changed;
    }
    bool touch(int x, int y, bool wasDown, const ShellGeometry &g) {
        if (x < 0 || x >= g.width || y < ShellGeometry::contentTop || y >= g.height - g.footer)
            return false;
        if (!wasDown && y < ShellGeometry::contentTop + 24) {
            browsing = x >= g.width / 2;
            cancelTouch();
            return true;
        }
        if (browsing) {
            if (wasDown)
                return false;
            if (backControl(g).contains(x, y)) {
                browsing = false;
                return true;
            }
            if (y < catalogTop()) {
                category = std::min(3u, unsigned(x) * 4 / unsigned(g.width));
                page = 0;
                return true;
            }

            if (previousControl(g).contains(x, y)) {
                if (page > 0)
                    --page;
                return true;
            }
            if (nextControl(g).contains(x, y)) {
                if (page + 1 < pages(g))
                    ++page;
                return true;
            }
            if (y >= actionBarTop(g))
                return true;
            const auto index = std::size_t(page) * rows(g) + unsigned(y - catalogTop()) / 26;
            if (index < categorySize()) {
                append(categoryEntry(index).symbol);
                browsing = false;
                return true;
            }
            return false;
        }
        const auto geometry = expressionGeometry(g);
        if (!wasDown && backControl(g).contains(x, y))
            return true; // Parent routes this fixed control out of Units.
        if (wasDown) {
            int dx = 0, dy = 0;
            if (inputDrag.move(x, y, dx, dy)) {
                follow_ = false;
                inputView.pan(dx, dy, inputWidth_, inputHeight_, geometry.width - 32,
                              geometry.editorMathHeight());
                return true;
            }
            if (resultDrag.move(x, y, dx, dy)) {
                resultView.pan(dx, dy, resultWidth_, resultHeight_, geometry.width - 32,
                               geometry.resultMathHeight());
                return true;
            }
            return false;
        }
        if (y >= geometry.top + 24 && y < geometry.resultTop() - 3)
            inputDrag.begin(x, y);
        else if (answer && y >= geometry.resultTop() + 22 && y < geometry.height - geometry.footer)
            resultDrag.begin(x, y);
        return false;
    }
    template <class Canvas>
    void paint(Canvas &c, const CalculatorShell &s, MathRenderer &inputRenderer,
               MathRenderer &outputRenderer, bool visible) {
        const auto g = expressionGeometry(s.geometry);
        auto p = s.colors();
        c.fillScreen(p.background);
        if (browsing) {
            s.chrome(c, false);
            paintCatalog(c, s);
            return;
        }
        c.fillRoundRect(6, g.top, g.width - 12, g.editorHeight() - 3, 7, p.panel);
        c.label(16, g.top + 8, "EXPRESSION", p.muted);
        c.fillRoundRect(6, g.resultTop(), g.width - 12, g.height - g.footer - g.resultTop() - 3, 7,
                        p.panel);
        paintTabs(c, s);
        c.fillRect(14, g.resultTop() + 6, g.width - 28, 14, p.raised);
        c.label(16, g.resultTop() + 8, "RESULT / DOUBLE", p.positive);
        auto frame = inputRenderer.update(editor.root(), 16, editor.cursorRow(),
                                          editor.cursorOffset(), visible);
        inputWidth_ = frame.layout.width + 2;
        inputHeight_ = frame.layout.height;
        if (follow_)
            for (const auto &stop : frame.layout.stops)
                if (stop.row == editor.cursorRow() && stop.offset == editor.cursorOffset()) {
                    inputView.follow(stop.bounds, inputWidth_, inputHeight_, g.width - 32,
                                     g.editorMathHeight());
                    break;
                }
        c.clip(14, g.top + 24, g.width - 28, g.editorMathHeight() + 4);
        c.math(frame.layout, 16 - inputView.x, g.top + 26 - inputView.y, p.text);
        c.resetClip();
        c.clip(14, g.resultTop() + 22, g.width - 28, g.resultMathHeight() + 4);
        if (answer) {
            auto text = display(result(s.engineeringImaginary));
            if (!resultBox_ || text != presented_) {
                presented_ = text;
                resultBox_ = std::make_unique<MathBox>(BoxKind::Text, text);
            }
            const auto &layout = outputRenderer.measureResult(*resultBox_, 16);
            resultWidth_ = layout.width;
            resultHeight_ = layout.height;
            resultView.limit(resultWidth_, resultHeight_, g.width - 32, g.resultMathHeight());
            c.math(layout, 16 - resultView.x, g.resultTop() + 24 - resultView.y, p.text);
        } else
            c.label(16, g.resultTop() + 28, "Enter quantities, then EXE", p.muted);
        c.resetClip();
        paintBackControl(c, s.geometry, p);
        s.chrome(c);
    }

  private:
    template <class Canvas> void paintTabs(Canvas &c, const CalculatorShell &s) const {
        auto p = s.colors();
        for (unsigned i = 0; i < 2; ++i) {
            int x = int(i) * s.geometry.width / 2, w = s.geometry.width / 2;
            const bool active = browsing == bool(i);
            paintTab(c, x + 4, ShellGeometry::contentTop, w - 8, 22, active, p);
            c.label(x + 12, ShellGeometry::contentTop + 7, i ? "UNITS" : "EXPRESSION",
                    active ? p.accent : p.muted);
        }
    }
    template <class Canvas> void paintCatalog(Canvas &c, const CalculatorShell &s) {
        const auto &g = s.geometry;
        auto p = s.colors();
        paintTabs(c, s);
        page = std::min(page, pages(g) - 1);
        const char *names[] = {"ELEC", "ENG", "CHEM", "ECON"};
        for (unsigned i = 0; i < 4; ++i) {
            int x = int(i) * g.width / 4, w = g.width / 4;
            paintTab(c, x + 3, ShellGeometry::contentTop + 26, w - 6, 21, category == i, p);
            c.label(x + 9, ShellGeometry::contentTop + 33, names[i],
                    category == i ? p.accent : p.muted);
        }
        for (unsigned r = 0; r < rows(g); ++r) {
            auto index = std::size_t(page) * rows(g) + r;
            if (index >= categorySize())
                break;
            auto entry = categoryEntry(index);
            int y = catalogTop() + int(r) * 26;
            paintListRow(c, 6, y, g.width - 12, 24, false, p);
            c.label(12, y + 8, display(entry.symbol), p.accent);
            c.label(
                116, y + 8,
                std::string(entry.label).substr(0, std::size_t(std::max(1, (g.width - 128) / 6))),
                p.text);
        }
        paintBackControl(c, g, p);
        paintPageControls(c, g, p, page, pages(g));
    }
    bool follow_ = true;
    int inputWidth_ = 0, inputHeight_ = 0, resultWidth_ = 0, resultHeight_ = 0;
    std::string presented_;
    std::unique_ptr<MathBox> resultBox_;
    std::shared_ptr<const std::vector<std::string>> namedMemoryNames_;
    static std::string literalInput(std::string text) {
        // Keep Greek letters while typing so a multi-letter memory can be
        // completed one key at a time. Treat the micro sign as Greek mu.
        for (std::size_t at = 0; (at = text.find("µ", at)) != std::string::npos; at += 2)
            text.replace(at, 2, "μ");
        return text;
    }
    void normalizeUnitNames(AstNode &node) const {
        if (node.type == NodeType::Variable) {
            node.text = namedMemoryNames_ ? units::normalizeInput(node.text, *namedMemoryNames_)
                                          : units::normalizeInput(node.text);
        }
        if (node.left)
            normalizeUnitNames(*node.left);
        if (node.right)
            normalizeUnitNames(*node.right);
        for (auto &argument : node.arguments)
            normalizeUnitNames(*argument);
    }
    void commit(MathEditor candidate) {
        if (candidate.sourceText().size() > 384)
            throw std::length_error("Units expression limit: 384 characters");
        editor = std::move(candidate);
        answer.reset();
        follow_ = true;
    }
};
} // namespace dentaku::ui
