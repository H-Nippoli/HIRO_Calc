#pragma once
#include "calculator_shell.hpp"
#include "core/workspace/calculation_workspace.hpp"
#include "core/greek_letters.hpp"
#include <optional>
namespace dentaku::ui {
class WorkspaceView {
  public:
    bool variables = false, editing = false;
    std::size_t selection = 0;
    unsigned field = 0;
    std::string draft, error;
    static constexpr int inputKeysOffset = 82;
    static bool calculationScreen(Screen s) {
        return s == Screen::Calculate || s == Screen::Advanced;
    }
    int rows(const ShellGeometry &g) const {
        return std::max(1, (actionBarTop(g) - ShellGeometry::contentTop - 26) / 38);
    }
    static int inputKeysHeight(const ShellGeometry &g) {
        return std::max(1, (actionBarTop(g) - (ShellGeometry::contentTop + inputKeysOffset)) / 5);
    }
    static std::string utf8Prefix(const std::string &text, std::size_t byteBudget) {
        std::size_t end = 0;
        while (end < text.size()) {
            const auto next = language::nextUtf8Offset(text, end);
            if (next > byteBudget)
                break;
            end = next;
        }
        return text.substr(0, end);
    }
    static ControlRect inputKeyRect(unsigned i, const ShellGeometry &g) {
        const int top = ShellGeometry::contentTop + inputKeysOffset, h = inputKeysHeight(g),
                  w = g.width / 4;
        return {int(i % 4) * w + 2, top + int(i / 4) * h, w - 4, h - 2};
    }
    void move(int delta, std::size_t count) {
        selection = count ? std::size_t(std::clamp(int(selection) + delta, 0, int(count) - 1)) : 0;
        error.clear();
    }
    void begin(const workspace::Parameter &p) {
        editing = true;
        field = 0;
        draft = p.value;
        error.clear();
    }
    void chooseField(unsigned next, const workspace::Parameter &p) {
        field = next;
        draft = field == 0 ? p.value : field == 1 ? p.step : field == 2 ? p.minimum : p.maximum;
        error.clear();
    }
    // Consume calculator editing commands while the Advanced variables panel is
    // active so they cannot leak through to the hidden main expression.
    bool editorCommand(const std::string &command) {
        if (!variables)
            return false;
        if (command == "exe" || command == "cancel" || command == "up" || command == "down" ||
            command == "left" || command == "right" || command == "vars" ||
            command == "expression" || command == "graph" || command == "graph2d" ||
            command == "graph3d" || command == "menu" || command == "history" ||
            command == "settings" || command == "units" || command == "apps" ||
            command == "storage" || command == "home" || command == "calc" || command == "advanced")
            return false;

        auto fail = [&](const char *message) {
            error = message;
            return true;
        };
        auto append = [&](const std::string &text) {
            if (!editing)
                return true;
            if (draft.size() + text.size() > 128)
                return fail("Parameter value length limit");
            draft += text;
            error.clear();
            return true;
        };
        if (command == "+" || command == "-") {
            if (editing)
                return append(command);
            error.clear();
            return true;
        }
        if (command.rfind("text ", 0) == 0) {
            if (command.size() == 5)
                return fail("Empty parameter input");
            return append(command.substr(5));
        }
        if (command == "clear" || command == "AC") {
            if (editing) {
                draft.clear();
                error.clear();
            } else
                error.clear();
            return true;
        }
        if (command == "del") {
            if (editing && !draft.empty())
                draft.erase(language::previousUtf8Offset(draft, draft.size()));
            error.clear();
            return true;
        }
        if (command.rfind("function ", 0) == 0 || command == "sin" || command == "cos" ||
            command == "tan" || command == "asin" || command == "acos" || command == "atan" ||
            command == "sqrt" || command == "exp" || command == "ln" || command == "log" ||
            command == "abs" || command == "complex") {
            std::string name = command.rfind("function ", 0) == 0 ? command.substr(9) : command;
            const auto space = name.find(' ');
            if (space != std::string::npos)
                name.resize(space);
            static const char *allowed[] = {"sin",  "cos", "tan", "asin", "acos", "atan",
                                            "sqrt", "exp", "ln",  "log",  "abs",  "complex"};
            bool supported = false;
            for (const auto *candidate : allowed)
                supported |= name == candidate;
            if (!supported)
                return fail("Unsupported parameter function");
            return append(name + "(");
        }
        if (command == "root")
            return append("sqrt(");
        if (command == "frac")
            return append("/");
        if (command == "power")
            return append("^");
        if (command == "square")
            return append("^2");
        if (command == "times10")
            return append("e");
        if (command == "paren")
            return append("(");

        static const char *nonScalar[] = {
            "diff",    "partial",  "integral", "defintegral", "eval",   "demo", "doubleintegrate",
            "fourier", "ifourier", "matrix",   "det",         "inverse"};
        for (const auto *unsupported : nonScalar) {
            if (command == unsupported || command.rfind(std::string(unsupported) + " ", 0) == 0)
                return fail("Unsupported parameter command");
        }
        return false;
    }
    void accept(workspace::CalculationWorkspace &w) {
        try {
            const auto p = w.parameters().at(selection);
            if (field == 0)
                w.set(p.name, draft);
            else
                w.range(p.name, field == 2 ? draft : p.minimum, field == 3 ? draft : p.maximum,
                        field == 1 ? draft : p.step);
            editing = false;
            error.clear();
        } catch (const std::exception &e) {
            error = e.what();
            throw;
        }
    }
    static const char *key(unsigned i) {
        static const char *keys[] = {"7", "8", "9", "DEL", "4", "5", "6",    "CLR", "1",  "2",
                                     "3", "-", "0", ".",   "/", "i", "BACK", "+",   "pi", "OK"};
        return keys[i];
    }
    void input(unsigned i, workspace::CalculationWorkspace &w) {
        error.clear();
        const std::string text = key(i);
        if (text == "BACK")
            editing = false;
        else if (text == "OK")
            accept(w);
        else if (text == "CLR" || text == "UNSET")
            draft.clear();
        else if (text == "DEL") {
            if (!draft.empty())
                draft.erase(language::previousUtf8Offset(draft, draft.size()));
        } else if (draft.size() + text.size() <= 128)
            draft += text;
    }
    template <class Canvas> void tabs(Canvas &c, const CalculatorShell &s) const {
        auto p = s.colors();
        const int y = ShellGeometry::contentTop;
        c.fillRect(0, y, s.geometry.width, 24, p.background);
        paintTab(c, 6, y, 98, 22, !variables, p);
        c.label(22, y + 7, "EXPRESSION", variables ? p.muted : p.accent);
        paintTab(c, 110, y, s.geometry.width - 116, 22, variables, p);
        c.label(120, y + 7, "VARIABLES / +/-", variables ? p.accent : p.muted);
    }
    template <class Canvas>
    void paint(Canvas &c, const CalculatorShell &s,
               const workspace::CalculationWorkspace &w) const {
        auto g = s.geometry;
        g.top = ShellGeometry::contentTop;
        auto p = s.colors();
        c.fillScreen(p.background);
        s.chrome(c);
        c.fillRect(0, g.height - g.footer, g.width, g.footer, p.background);
        if (editing && !w.parameters().empty()) {
            const auto &entry = w.parameters().at(selection);
            const char *fields[] = {"VALUE", "STEP", "MIN", "MAX"};
            for (unsigned i = 0; i < 4; ++i) {
                int x = int(i) * g.width / 4;
                paintTab(c, x + 2, g.top, g.width / 4 - 4, 22, i == field, p);
                c.label(x + 10, g.top + 7, fields[i], i == field ? p.accent : p.muted);
            }
            c.text(10, g.top + 27,
                   utf8Prefix(entry.name, std::size_t(std::max(1, (g.width - 20) / 8))), p.accent,
                   14);
            const auto visible = std::size_t(std::max(1, (g.width - 20) / 8));
            std::size_t start = 0;
            std::size_t remaining = 0;
            for (std::size_t at = 0; at < draft.size(); ++remaining)
                at = language::nextUtf8Offset(draft, at);
            while (start < draft.size()) {
                if (remaining <= visible)
                    break;
                const auto next = language::nextUtf8Offset(draft, start);
                start = next;
                --remaining;
            }
            c.text(10, g.top + 44,
                   draft.empty() ? "(unset)"
                                 : displayImaginary(draft.substr(start), s.engineeringImaginary),
                   p.text, 16);
            if (!error.empty())
                c.label(10, g.top + 65,
                        error.substr(0, std::size_t(std::max(1, (g.width - 20) / 6))), p.danger);
            for (unsigned i = 0; i < 20; ++i) {
                if (i == 16)
                    continue;
                const auto r = inputKeyRect(i, g);
                paintButton(c, r,
                            std::string(key(i)) == "i" && s.engineeringImaginary ? "j" : key(i), p);
            }
            paintBackControl(c, g, p);
            paintButton(c, previousControl(g), "PREV", p, field > 0);
            paintButton(c, nextControl(g), "NEXT", p, field < 3);
            return;
        }
        tabs(c, s);
        const auto first = selection / std::size_t(rows(g)) * rows(g);
        for (int r = 0; r < rows(g); ++r) {
            auto i = first + r;
            if (i >= w.parameters().size())
                break;
            const auto &entry = w.parameters()[i];
            int y = g.top + 26 + r * 38;
            paintListRow(c, 6, y, g.width - 12, 35, i == selection, p);
            c.text(12, y + 3, utf8Prefix(entry.name, 12), p.accent, 14);
            c.clip(106, y, g.width - 174, 35);
            c.text(108, y + 4,
                   entry.value.empty() ? "unset"
                                       : displayImaginary(entry.value, s.engineeringImaginary),
                   p.text, 16);
            c.resetClip();
            c.label(12, y + 23, "step " + entry.step.substr(0, 8), p.muted);
            c.fillRoundRect(g.width - 62, y + 4, 26, 26, 4, p.panel);
            c.text(g.width - 54, y + 8, "-", p.accent, 16);
            c.fillRoundRect(g.width - 32, y + 4, 26, 26, 4, p.panel);
            c.text(g.width - 24, y + 8, "+", p.accent, 16);
        }
        if (w.parameters().empty())
            c.text(12, g.top + 66, "Enter a formula to add variables", p.muted, 14);
        if (!error.empty())
            c.label(10, g.historyNavigationTop() - 12,
                    error.substr(0, std::size_t(std::max(1, (g.width - 20) / 6))), p.danger);
        const auto pages = (w.parameters().size() + rows(g) - 1) / rows(g);
        paintBackControl(c, g, p);
        paintPageControls(c, g, p, unsigned(pages ? first / rows(g) : 0),
                          unsigned(std::max<std::size_t>(1, pages)));
        paintButton(c, {132, actionBarTop(g), 50, 22}, "EDIT", p, !w.parameters().empty(), true);
    }
};
}
