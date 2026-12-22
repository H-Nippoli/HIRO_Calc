#pragma once
#include "calculator_shell.hpp"
#include "math_layout.hpp"
#include "math_viewport.hpp"
#include "core/extensions/runtime.hpp"
#include <functional>
#include <memory>
#include <optional>

namespace dentaku::ui {
// Only the catalogue and current input/result survive a run. Program code is
// read afresh into the worker request, never embedded in the firmware image.
class SdApps {
  public:
    using Reader = std::function<std::string(const std::string &, std::size_t)>;
    std::vector<extensions::CatalogEntry> entries;
    std::vector<extensions::Input> inputs;
    std::vector<std::string> values;
    MathEditor editor;
    MathViewport inputView, resultView;
    MathDrag inputDrag, resultDrag;
    std::unique_ptr<MathBox> answer;
    std::string id, title, error;
    std::size_t selection = 0, field = 0;
    bool opened = false, resultPage = false;
    unsigned generation = 0;
    extensions::Limits limits;

    SdApps() {
        editor.configure(2048, true);
    }
    void setNamedMemoryNames(std::shared_ptr<const std::vector<std::string>> names) noexcept {
        namedMemoryNames_ = std::move(names);
        editor.setNamedMemoryNames(namedMemoryNames_);
    }
    void setNamedMemoryNames(std::vector<std::string> names) {
        setNamedMemoryNames(std::make_shared<const std::vector<std::string>>(std::move(names)));
    }
    static int rows(const ShellGeometry &g) {
        return std::max(1, (actionBarTop(g) - g.top) / 28);
    }
    static int mathTop(const ShellGeometry &g) {
        return g.top + 72;
    }
    static int mathHeight(const ShellGeometry &g) {
        return std::max(8, actionBarTop(g) - mathTop(g) - 12);
    }
    void reload(const Reader &read) {
        auto candidate = extensions::parseIndex(read("index.json", 16384), limits);
        entries = std::move(candidate);
        selection = 0;
        error.clear();
        close();
    }
    void open(const Reader &read) {
        if (selection >= entries.size())
            throw std::runtime_error("SD app list is empty; copy /dentaku/apps");
        const auto &entry = entries[selection];
        auto program = extensions::parseProgram(read(entry.file, limits.maxProgramBytes), limits);
        if (program.id != entry.id)
            throw std::runtime_error("SD app id differs from index");
        // Build the editor before committing a new program's metadata.
        MathEditor next;
        std::vector<std::string> defaults;
        for (const auto &input : program.inputs)
            defaults.push_back(input.defaultExpression);
        next = loadedEditor(defaults.empty() ? "" : defaults.front(), namedMemoryNames_);
        inputs = std::move(program.inputs);
        values = std::move(defaults);
        id = std::move(program.id);
        title = std::move(program.title);
        editor = std::move(next);
        field = 0;
        opened = true;
        resultPage = false;
        answer.reset();
        error.clear();
        inputView = {};
        resultView = {};
        follow_ = true;
        ++generation;
    }
    void close() {
        opened = resultPage = false;
        inputs.clear();
        values.clear();
        id.clear();
        title.clear();
        answer.reset();
        editor.key(Key::Clear);
        inputView = {};
        resultView = {};
        cancelTouch();
        ++generation;
    }
    void unload() {
        close();
        std::vector<extensions::CatalogEntry>().swap(entries);
        error.clear();
    }
    void move(int delta, const ShellGeometry &g) {
        if (opened) {
            choose(int(field) + delta);
            return;
        }
        if (!entries.empty())
            selection = std::size_t(std::clamp(int(selection) + delta, 0, int(entries.size()) - 1));
        (void)g;
    }
    void choose(int index) {
        if (!opened || values.empty())
            return;
        saveInput();
        auto selected = std::size_t(std::clamp(index, 0, int(values.size()) - 1));
        auto next = loadedEditor(values[selected], namedMemoryNames_);
        editor = std::move(next);
        field = selected;
        resultPage = false;
        inputView = {};
        follow_ = true;
        cancelTouch();
    }
    void saveInput() {
        if (opened && field < values.size())
            values[field] = editor.sourceText();
    }
    std::string snapshot() {
        saveInput();
        std::string text = "SD2:" + std::to_string(values.size()) + ":";
        for (std::size_t i = 0; i < values.size(); ++i) {
            const auto &name = inputs[i].name;
            const auto &value = values[i];
            text += std::to_string(name.size()) + ":" + name + std::to_string(value.size()) + ":" +
                    value;
        }
        return text;
    }
    void restore(const std::string &text) {
        if (text.rfind("SD2:", 0) != 0)
            throw std::runtime_error("Invalid SD app history");
        std::size_t pos = 4;
        auto number = [&] {
            std::size_t n = 0, count = 0;
            while (pos < text.size() && text[pos] >= '0' && text[pos] <= '9') {
                if (++count > 6)
                    throw std::runtime_error("Invalid SD app history length");
                n = n * 10 + std::size_t(text[pos++] - '0');
            }
            if (!count || pos >= text.size() || text[pos++] != ':')
                throw std::runtime_error("Invalid SD app history length");
            return n;
        };
        const auto count = number();
        if (count != inputs.size())
            throw std::runtime_error("SD app inputs changed since history");
        std::vector<std::string> candidate;
        std::size_t total = 0;
        for (std::size_t i = 0; i < count; ++i) {
            const auto nameLength = number();
            if (nameLength > 32 || nameLength > text.size() - pos ||
                text.substr(pos, nameLength) != inputs[i].name)
                throw std::runtime_error("SD app input names changed since history");
            pos += nameLength;
            const auto length = number();
            if (length > limits.maxExpressionLength || length > text.size() - pos ||
                (total += length) > 8192)
                throw std::length_error("SD app history exceeds input limits");
            candidate.push_back(text.substr(pos, length));
            pos += length;
        }
        if (pos != text.size())
            throw std::runtime_error("Trailing SD app history data");
        auto next = loadedEditor(candidate.empty() ? "" : candidate.front(), namedMemoryNames_);
        values = std::move(candidate);
        editor = std::move(next);
        field = 0;
        resultPage = false;
        answer.reset();
        inputView = {};
        follow_ = true;
    }
    std::string program(const Reader &read) {
        if (!opened || selection >= entries.size())
            throw std::runtime_error("Choose an SD app first");
        saveInput();
        return read(entries[selection].file, limits.maxProgramBytes);
    }
    void append(const std::string &text) {
        edit([&](MathEditor &e) { e.insertLiteral(text); });
    }
    void key(Key key) {
        edit([&](MathEditor &e) { e.key(key); });
    }
    void function(const std::string &name, std::size_t slots = 0) {
        edit([&](MathEditor &e) {
            if (!e.insertFunction(name, slots))
                throw std::runtime_error("Unknown function template");
        });
    }
    void showResult(const AstNode &ast) {
        answer = boxFromAst(ast);
        resultView = {};
        resultPage = true;
        error.clear();
        cancelTouch();
    }
    void cancelTouch() {
        inputDrag.end();
        resultDrag.end();
    }
    bool release(MathRenderer &renderer, const ShellGeometry &g) {
        bool changed = false;
        if (opened && !resultPage && inputDrag.active && !inputDrag.moved) {
            const auto stop = renderer.hitTest(inputDrag.startX - 16 + inputView.x,
                                               inputDrag.startY - mathTop(g) + inputView.y);
            if (stop)
                changed = editor.select(stop->row, stop->offset);
            follow_ = true;
        }
        cancelTouch();
        return changed;
    }
    enum class Action { None, Changed, Back, Open, Reload, Run, Stop };
    Action touch(int x, int y, bool held, const ShellGeometry &g, bool busy) {
        if (x < 0 || x >= g.width || y < g.top || y >= g.height - g.footer)
            return Action::None;
        if (held) {
            int dx = 0, dy = 0;
            if (inputDrag.move(x, y, dx, dy)) {
                follow_ = false;
                inputView.pan(dx, dy, inputWidth_, inputHeight_, g.width - 32, mathHeight(g));
                return Action::Changed;
            }
            if (resultDrag.move(x, y, dx, dy)) {
                resultView.pan(dx, dy, resultWidth_, resultHeight_, g.width - 32, mathHeight(g));
                return Action::Changed;
            }
            return Action::None;
        }
        if (backControl(g).contains(x, y)) {
            if (opened) {
                if (!busy)
                    close();
                return Action::Changed;
            }
            return Action::Back;
        }
        if (ControlRect{132, actionBarTop(g), 50, 22}.contains(x, y)) {
            if (opened)
                return busy ? Action::Stop : Action::Run;
            return Action::Reload;
        }
        if (previousControl(g).contains(x, y) || nextControl(g).contains(x, y)) {
            if (busy && opened)
                return Action::None;
            const bool left = previousControl(g).contains(x, y);
            const bool previous = opened ? field > 0 : selection >= std::size_t(rows(g));
            const bool next =
                opened ? field + 1 < values.size()
                       : (selection / std::size_t(rows(g)) + 1) * rows(g) < entries.size();
            if (left ? previous : next) {
                move((left ? -1 : 1) * (opened ? 1 : rows(g)), g);
                return Action::Changed;
            }
            return Action::None;
        }
        if (y >= actionBarTop(g))
            return Action::None;
        if (!opened) {
            const auto row = std::size_t((y - g.top) / 28);
            if (row >= std::size_t(rows(g)))
                return Action::None;
            const auto index = selection / std::size_t(rows(g)) * rows(g) + row;
            if (index < entries.size()) {
                selection = index;
                return Action::Open;
            }
            return Action::None;
        }
        if (y >= g.top + 24 && y < g.top + 48) {
            resultPage = x >= g.width / 2;
            cancelTouch();
            return Action::Changed;
        }
        if (y >= mathTop(g) && y < actionBarTop(g)) {
            if (resultPage && answer)
                resultDrag.begin(x, y);
            else if (!resultPage && !busy)
                inputDrag.begin(x, y);
        }
        return Action::None;
    }
    template <class Canvas>
    void paint(Canvas &c, const CalculatorShell &s, MathRenderer &in, MathRenderer &out,
               bool visible) {
        const auto &g = s.geometry;
        const auto p = s.colors();
        c.fillScreen(p.background);
        if (!opened) {
            const auto first = selection / std::size_t(rows(g)) * rows(g);
            for (int row = 0; row < rows(g); ++row) {
                auto i = first + row;
                if (i >= entries.size())
                    break;
                paintListRow(c, 6, g.top + row * 28, g.width - 12, 25, i == selection, p);
                c.label(12, g.top + row * 28 + 9, entries[i].title, p.text);
            }
            if (entries.empty())
                c.label(12, g.top + 12, "Copy /dentaku/apps to MicroSD", p.muted);
        } else {
            c.label(12, g.top + 7, title, p.accent);
            for (int i = 0; i < 2; ++i) {
                const int x = i * g.width / 2;
                paintTab(c, x + 4, g.top + 24, g.width / 2 - 8, 22, resultPage == bool(i), p);
                c.label(x + 12, g.top + 31, i ? "RESULT / DOUBLE" : "INPUTS",
                        resultPage == bool(i) ? p.accent : p.muted);
            }
            if (resultPage) {
                c.label(12, g.top + 55, "Radians / approximate result", p.positive);
                if (answer) {
                    const auto &layout = out.measureResult(*answer, 16);
                    resultWidth_ = layout.width;
                    resultHeight_ = layout.height;
                    resultView.limit(resultWidth_, resultHeight_, g.width - 32, mathHeight(g));
                    c.clip(14, mathTop(g), g.width - 28, mathHeight(g));
                    c.math(layout, 16 - resultView.x, mathTop(g) - resultView.y, p.text);
                    c.resetClip();
                } else
                    c.label(16, mathTop(g) + 8, s.busy ? "Running..." : "RUN to calculate",
                            s.busy ? p.warning : p.muted);
            } else if (!inputs.empty()) {
                const auto label = std::to_string(field + 1) + "/" + std::to_string(inputs.size()) +
                                   " " + inputs[field].label;
                c.label(12, g.top + 55,
                        label.substr(0, std::size_t(std::max(1, (g.width - 24) / 6))), p.accent);
                auto frame = in.update(editor.root(), 16, editor.cursorRow(), editor.cursorOffset(),
                                       visible && !s.busy);
                inputWidth_ = frame.layout.width + 2;
                inputHeight_ = frame.layout.height;
                if (follow_)
                    for (const auto &stop : frame.layout.stops)
                        if (stop.row == editor.cursorRow() &&
                            stop.offset == editor.cursorOffset()) {
                            inputView.follow(stop.bounds, inputWidth_, inputHeight_, g.width - 32,
                                             mathHeight(g));
                            break;
                        }
                c.clip(14, mathTop(g), g.width - 28, mathHeight(g));
                c.math(frame.layout, 16 - inputView.x, mathTop(g) - inputView.y, p.text);
                c.resetClip();
            }
        }
        if (!error.empty()) {
            const auto width = std::size_t(std::max(1, (g.width - 24) / 6));
            const int y = actionBarTop(g) - 38;
            c.fillRect(6, y, g.width - 12, 36, p.panel);
            c.label(12, y + 4, error.substr(0, width), p.danger);
            c.label(12, y + 18, error.substr(std::min(width, error.size()), width), p.danger);
        }
        s.chrome(c, false);
        paintBackControl(c, g, p);
        if (!opened)
            paintButton(c, {132, actionBarTop(g), 50, 22}, "RELOAD", p);
        if (opened) {
            paintButton(c, {132, actionBarTop(g), 50, 22}, s.busy ? "STOP" : "RUN", p, true,
                        s.busy);
            paintPageControls(c, g, p, unsigned(field),
                              unsigned(std::max<std::size_t>(1, values.size())));
        } else
            paintPageControls(
                c, g, p, unsigned(selection / std::size_t(rows(g))),
                unsigned(std::max<std::size_t>(1, (entries.size() + rows(g) - 1) / rows(g))));
    }

  private:
    static MathEditor
    loadedEditor(const std::string &text,
                 const std::shared_ptr<const std::vector<std::string>> &namedMemoryNames) {
        MathEditor next;
        next.configure(2048, true);
        next.setNamedMemoryNames(namedMemoryNames);
        if (text.empty())
            return next;
        try {
            auto ast = Parser(tokenize(text, true), 24).parse();
            next.load(*ast, true);
        } catch (const std::bad_alloc &) {
            throw;
        } catch (const std::exception &) {
            next = MathEditor{};
            next.setNamedMemoryNames(namedMemoryNames);
            next.configure(2048, true);
            next.insertLiteral(text);
        }
        return next;
    }
    bool follow_ = true;
    int inputWidth_ = 0, inputHeight_ = 0, resultWidth_ = 0, resultHeight_ = 0;
    std::shared_ptr<const std::vector<std::string>> namedMemoryNames_;
    template <class Edit> void edit(Edit change) {
        if (!opened || values.empty())
            throw std::runtime_error("Select an SD app input");
        MathEditor next(editor);
        change(next);
        if (next.sourceText().size() > limits.maxExpressionLength)
            throw std::length_error("SD app input exceeds limit");
        editor = std::move(next);
        answer.reset();
        error.clear();
        resultPage = false;
        follow_ = true;
    }
};
} // namespace dentaku::ui
