#pragma once
#include "calculator_shell.hpp"
#include "control_style.hpp"
#include "math_layout.hpp"
#include "graph/graph.hpp"
#include "graph_painter.hpp"
#include "math_viewport.hpp"
#include "core/parser.hpp"
#include "core/tokenizer.hpp"
#include "core/greek_letters.hpp"
#include <array>
#include <memory>
#include <stdexcept>

namespace dentaku::ui {
enum class GraphEditAction { None, Changed, Plot, Cancel };
class GraphFunctionEditor {
  public:
    explicit GraphFunctionEditor(std::size_t count = config::graphFunctions) : definitions_(count) {
        input_.configure(512, true);
    }
    void open(const std::vector<std::string> &expressions) {
        if (expressions.size() > definitions_.size())
            throw std::length_error("Too many graph functions");
        for (const auto &expression : expressions)
            validateText(expression);
        std::fill(definitions_.begin(), definitions_.end(), graph::CurveDefinition{});
        for (std::size_t i = 0; i < expressions.size(); ++i)
            definitions_[i].first = expressions[i];
        selected_ = 0;
        field_ = 0;
        scrollX_ = scrollY_ = 0;
        followCursor_ = false;
        resetInput();
    }
    void openDefinitions(const std::vector<graph::CurveDefinition> &values) {
        if (values.size() > definitions_.size())
            throw std::length_error("Too many graph functions");
        for (const auto &value : values) {
            validateText(value.first);
            validateText(value.second);
            validateText(value.lower);
            validateText(value.upper);
        }
        std::fill(definitions_.begin(), definitions_.end(), graph::CurveDefinition{});
        std::copy(values.begin(), values.end(), definitions_.begin());
        selected_ = 0;
        field_ = 0;
        scrollX_ = scrollY_ = 0;
        followCursor_ = false;
        resetInput();
    }
    const std::vector<graph::CurveDefinition> &definitions() const {
        return definitions_;
    }
    std::vector<std::string> drafts() const {
        std::vector<std::string> values;
        for (const auto &d : definitions_)
            values.push_back(d.first);
        return values;
    }
    const std::string &text() const {
        return textAt(definitions_[selected_]);
    }
    std::size_t selected() const {
        return selected_;
    }
    static Rect previewBounds(const ShellGeometry &g) {
        return {12, g.top + 62, g.width - 24, std::max(8, g.height - g.footer - 26 - g.top - 96)};
    }
    void panPreview(int dx, int dy) {
        followCursor_ = false;
        scrollX_ = std::max(0, scrollX_ + dx);
        scrollY_ = std::max(0, scrollY_ + dy);
    }
    void cycleMode() {
        scrollX_ = scrollY_ = 0;
        followCursor_ = false;
        auto &mode = definitions_[selected_].mode;
        mode = static_cast<graph::CurveMode>((int(mode) + 1) % 5);
        field_ = 0;
        resetInput();
    }
    void nextField() {
        scrollX_ = scrollY_ = 0;
        followCursor_ = false;
        auto mode = definitions_[selected_].mode;
        field_ = mode == graph::CurveMode::Cartesian || mode == graph::CurveMode::Surface
                     ? 0
                     : (field_ + 1) % 4;
        if ((mode == graph::CurveMode::Polar || mode == graph::CurveMode::Sequence) && field_ == 1)
            field_ = 2;
        resetInput();
    }
    std::string fieldLabel() const {
        if (field_ == 2)
            return "lo=";
        if (field_ == 3)
            return "hi=";
        auto mode = definitions_[selected_].mode;
        if (mode == graph::CurveMode::Surface)
            return "z(x,y)=";
        if (mode == graph::CurveMode::Sequence)
            return "a(n)=";
        return mode == graph::CurveMode::Cartesian ? "y(x)="
               : mode == graph::CurveMode::Polar   ? "r(th)="
               : field_ == 0                       ? "x(t)="
                                                   : "y(t)=";
    }
    void move(int delta) {
        scrollX_ = scrollY_ = 0;
        followCursor_ = false;
        selected_ =
            std::size_t(std::clamp(int(selected_) + delta, 0, int(definitions_.size()) - 1));
        field_ = 0;
        resetInput();
    }
    const MathEditor &input() const {
        return input_;
    }
    void setNamedMemoryNames(std::shared_ptr<const std::vector<std::string>> names) noexcept {
        namedMemoryNames_ = std::move(names);
        input_.setNamedMemoryNames(namedMemoryNames_);
    }
    void setNamedMemoryNames(std::vector<std::string> names) {
        setNamedMemoryNames(std::make_shared<const std::vector<std::string>>(std::move(names)));
    }
    void moveCursor(int delta) {
        input_.key(delta < 0 ? Key::Left : Key::Right);
        followCursor_ = true;
    }
    void append(const std::string &text) {
        if (textAt(definitions_[selected_]).size() + text.size() > config::graphExpressionLength)
            throw std::length_error("Graph expression length limit");
        validateText(text);
        MathEditor candidate(input_);
        candidate.insertLiteral(text);
        auto source = candidate.sourceText();
        validateText(source);
        const bool atEnd = candidate.cursorRow() == candidate.root().id &&
                           candidate.cursorOffset() == candidate.root().children.size();
        if (atEnd &&
            source.find_first_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ/^(") !=
                std::string::npos) {
            try {
                auto parsed =
                    Parser(tokenize(source, false, input_.namedMemoryNames()), 16).parse();
                // Keep the graph's parser depth guard, then use the editor's
                // memory-aware multiplication rules for registered value names.
                if (!input_.namedMemoryNames().empty())
                    parsed = candidate.expression();
                candidate.load(*parsed, true);
            } catch (const std::exception &) {
            }
        }
        input_ = std::move(candidate);
        textAt(definitions_[selected_]) = std::move(source);
        followCursor_ = true;
    }
    void erase() {
        MathEditor candidate(input_);
        candidate.key(Key::Backspace);
        auto source = candidate.sourceText();
        if (source.size() > config::graphExpressionLength)
            throw std::length_error("Graph expression length limit");
        input_ = std::move(candidate);
        textAt(definitions_[selected_]) = std::move(source);
        followCursor_ = true;
    }
    void structuredKey(Key key) {
        MathEditor candidate(input_);
        candidate.key(key);
        commitInput(std::move(candidate));
    }
    void function(const std::string &name, std::size_t slots = 0) {
        MathEditor candidate(input_);
        if (!candidate.insertFunction(name, slots))
            throw std::invalid_argument("Unknown function template");
        commitInput(std::move(candidate));
    }
    void clear() {
        textAt(definitions_[selected_]).clear();
        input_.key(Key::Clear);
        scrollX_ = scrollY_ = 0;
        followCursor_ = false;
    }
    GraphEditAction touch(int x, int y, const ShellGeometry &geometry) {
        if (x < 6 || x >= geometry.width - 6)
            return GraphEditAction::None;
        if (y >= geometry.top && y < geometry.top + 22) {
            const auto index = selected_ / 4 * 4 + std::size_t((x - 6) * 4 / (geometry.width - 12));
            if (index < definitions_.size()) {
                selected_ = index;
                field_ = 0;
                scrollX_ = scrollY_ = 0;
                followCursor_ = false;
                resetInput();
            }
            return GraphEditAction::Changed;
        }
        if (y >= geometry.top + 24 && y < geometry.top + 52) {
            if (x >= geometry.width - 74)
                cycleMode();
            else
                nextField();
            return GraphEditAction::Changed;
        }
        if (backControl(geometry).contains(x, y))
            return GraphEditAction::Cancel;
        if (previousControl(geometry).contains(x, y)) {
            if (selected_ == 0)
                return GraphEditAction::None;
            move(-1);
            return GraphEditAction::Changed;
        }
        if (nextControl(geometry).contains(x, y)) {
            if (selected_ + 1 >= definitions_.size())
                return GraphEditAction::None;
            move(1);
            return GraphEditAction::Changed;
        }
        const auto bar = actionBarTop(geometry);
        if (y >= bar && y < bar + 22 && x >= 64 && x < geometry.width - 112)
            return GraphEditAction::Plot;
        return GraphEditAction::None;
    }
    template <class Canvas>
    void paint(Canvas &c, const CalculatorShell &shell, const MathLayout &field,
               bool cursorVisible = true) const {
        const auto p = shell.colors();
        const auto &g = shell.geometry;
        c.fillScreen(p.background);
        for (int i = 0; i < 4; ++i) {
            const auto index = selected_ / 4 * 4 + i;
            if (index >= definitions_.size())
                break;
            const int x = 6 + i * (g.width - 12) / 4;
            c.fillRoundRect(x, g.top, (g.width - 12) / 4 - 2, 20, 4,
                            index == selected_ ? p.selection : p.panel);
            const auto series = shell.graphSurface
                                    ? surfaceSeriesColor(index, shell.light)
                                    : graphSeriesColor(index, shell.light, p.accent, p.warning);
            c.fillRect(x + 4, g.top + 4, 3, 12, series);
            if (index == selected_)
                c.fillRect(x + 4, g.top + 18, (g.width - 12) / 4 - 10, 2, series);
            c.label(x + 8, g.top + 7,
                    "y" + std::to_string(index + 1) +
                        (definitions_[index].first.empty() ? " --" : " SET"),
                    index == selected_ ? series : p.muted);
        }
        c.fillRoundRect(6, g.top + 24, g.width - 84, 28, 4, p.panel);
        c.fillRoundRect(g.width - 74, g.top + 24, 68, 28, 4, p.panel);
        const char *modes[] = {"Y(X)", "X/Y(T)", "POLAR", "SEQ", "Z(XY)"};
        c.label(g.width - 70, g.top + 35, modes[int(definitions_[selected_].mode)], p.accent);
        c.label(10, g.top + 35, fieldLabel(), p.accent);
        const int controls = actionBarTop(g);
        c.fillRoundRect(6, g.top + 56, g.width - 12, controls - g.top - 72, 5, p.raised);
        const auto view = previewBounds(g);
        // Reserve the insertion line in both blink phases to keep scrolling steady.
        const int contentWidth = field.width + 4;
        const CursorStop *caret = nullptr;
        for (const auto &stop : field.stops)
            if (stop.row == input_.cursorRow() && stop.offset == input_.cursorOffset()) {
                caret = &stop;
                break;
            }
        if (followCursor_) {
            if (caret) {
                MathViewport position{scrollX_, scrollY_};
                position.follow(caret->bounds, contentWidth, field.height, view.width, view.height);
                scrollX_ = position.x;
                scrollY_ = position.y;
            } else
                scrollX_ = std::max(0, contentWidth - view.width);
            followCursor_ = false;
        }
        scrollX_ = std::clamp(scrollX_, 0, std::max(0, contentWidth - view.width));
        scrollY_ = std::clamp(scrollY_, 0, std::max(0, field.height - view.height));
        c.clip(view.x, view.y, view.width, view.height);
        const int fieldY = view.y + std::max(0, (view.height - field.height) / 2) - scrollY_;
        drawX_ = view.x - scrollX_;
        drawY_ = fieldY;
        const auto blank = std::find_if(field.commands.begin(), field.commands.end(),
                                        [&](const DrawCommand &command) {
                                            return caret && command.kind == DrawKind::Placeholder &&
                                                   caret->bounds.contains(command.x, command.y) &&
                                                   caret->bounds.contains(command.x2, command.y2);
                                        });
        if (blank != field.commands.end() && !cursorVisible) {
            auto hidden = field;
            hidden.commands.erase(hidden.commands.begin() + (blank - field.commands.begin()));
            c.math(hidden, drawX_, drawY_, p.text);
        } else
            c.math(field, drawX_, drawY_, p.text);
        if (cursorVisible && blank == field.commands.end()) {
            if (caret)
                c.fillRect(drawX_ + caret->bounds.x + 2, drawY_ + caret->bounds.y, 2,
                           caret->bounds.height, p.accent);
            else
                c.fillRect(drawX_ + field.width + 2, fieldY + std::max(0, field.baseline - 12), 2,
                           16, p.accent);
        }
        c.resetClip();
        c.label(12, controls - 12, "Tap to edit / drag to view", p.muted);
        paintBackControl(c, g, p);
        paintButton(c, {g.width - 208, controls, 90, 22}, "PLOT", p, true, true);
        paintButton(c, previousControl(g), "PREV", p, selected_ > 0);
        paintButton(c, nextControl(g), "NEXT", p, selected_ + 1 < definitions_.size());
    }
    bool selectAt(int x, int y, const MathLayout &layout, const ShellGeometry &geometry) {
        if (!previewBounds(geometry).contains(x, y))
            return false;
        const CursorStop *nearest = nullptr;
        long best = 0;
        for (const auto &stop : layout.stops) {
            const auto &r = stop.bounds;
            const int dx = std::abs(x - drawX_ - (r.x + 2));
            const int dy = std::max({r.y - (y - drawY_), 0, (y - drawY_) - (r.y + r.height - 1)});
            const long distance = long(dx) * dx + long(dy) * dy * 4;
            if (!nearest || distance < best ||
                (distance == best && r.height < nearest->bounds.height)) {
                nearest = &stop;
                best = distance;
            }
        }
        if (!nearest)
            return false;
        followCursor_ = true;
        return input_.select(nearest->row, nearest->offset);
    }

  private:
    static void validateText(const std::string &text) {
        if (text.size() > config::graphExpressionLength)
            throw std::length_error("Graph expression length limit");
        for (std::size_t i = 0; i < text.size();) {
            const auto byte = static_cast<unsigned char>(text[i]);
            if (byte < 0x80) {
                if (byte < 32 || byte > 126 || byte == ';' || byte == '\\')
                    throw std::invalid_argument(
                        "Graph expression contains a control or forbidden character");
                ++i;
                continue;
            }
            const auto ch = dentaku::language::readUtf8(text, i);
            if (!ch.bytes || !dentaku::language::isGreekLetter(ch.codepoint))
                throw std::invalid_argument(
                    "Graph expression accepts only valid Greek Unicode characters");
            i += ch.bytes;
        }
    }
    void commitInput(MathEditor candidate) {
        auto source = candidate.sourceText();
        validateText(source);
        input_ = std::move(candidate);
        textAt(definitions_[selected_]) = std::move(source);
        followCursor_ = true;
    }
    void resetInput() {
        input_.key(Key::Clear);
        const auto &source = text();
        try {
            if (!source.empty())
                input_.load(*Parser(tokenize(source, false, input_.namedMemoryNames()), 16).parse(),
                            true);
        } catch (const std::exception &) {
            input_.key(Key::Clear);
            input_.insert(source);
        }
    }
    std::string &textAt(graph::CurveDefinition &d) {
        return field_ == 0 ? d.first : field_ == 1 ? d.second : field_ == 2 ? d.lower : d.upper;
    }
    const std::string &textAt(const graph::CurveDefinition &d) const {
        return field_ == 0 ? d.first : field_ == 1 ? d.second : field_ == 2 ? d.lower : d.upper;
    }
    std::vector<graph::CurveDefinition> definitions_;
    MathEditor input_;
    std::shared_ptr<const std::vector<std::string>> namedMemoryNames_;
    mutable int drawX_ = 0, drawY_ = 0;
    unsigned field_ = 0;
    std::size_t selected_ = 0;
    mutable int scrollX_ = 0, scrollY_ = 0;
    mutable bool followCursor_ = false;
};
} // namespace dentaku::ui
