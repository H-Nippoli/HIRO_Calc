#pragma once
#include "calculator_shell.hpp"
#include "key_modes.hpp"
#include "key_layout.hpp"

namespace dentaku::ui {
class KeymapViewer {
  public:
    unsigned mode = 0, page = 0, detailKey = 0, detailPage = 0;

    static int rows(const ShellGeometry &g) {
        return std::max(1, (g.historyNavigationTop() - g.top - 46) / 28);
    }
    static int columns(const ShellGeometry &g) {
        return std::max(1, (g.width - split(g) - 16) / 6);
    }
    static int split(const ShellGeometry &g) {
        return g.width * 3 / 5;
    }
    unsigned pages(const ShellGeometry &g) const {
        return (keypad::keyLayoutRows + rows(g) - 1) / rows(g);
    }
    static std::string faceLabel(const char *label) {
        const std::string full = label ? label : "";
        if (full.empty() || full == "UNASSIGNED" || full == "--")
            return "--";
        if (full == "SHIFT")
            return "SHFT";
        if (full == "ALPHA")
            return "ALPH";
        if (full == "HISTORY")
            return "HIST";
        if (full == "RIGHT")
            return "RGHT";
        if (full == "GRAPH")
            return "GRPH";
        if (full == "sin^-1")
            return "ASIN";
        if (full == "cos^-1")
            return "ACOS";
        if (full == "tan^-1")
            return "ATAN";
        if (full == "2nd derivative")
            return "D2DX";
        if (full == "Definite integral")
            return "DINT";
        if (full == "Integral" || full == "integral")
            return "INTG";
        if (full == "partial" || full == "Partial")
            return "d/dx";
        if (full == "square" || full == "Square")
            return "x^2";
        if (full == "solve" || full == "Solve")
            return "SOLV";
        if (full == "factor" || full == "Factor")
            return "FACT";
        if (full == "S<=>D")
            return "S<>D";
        if (full == "x10^n")
            return "10^n";
        return full.size() <= 4 ? full : full.substr(0, 4);
    }
    std::string detail(const keypad::KeyModes &keys) const {
        if (detailKey == 65)
            return "KEY65 / PWR / Fixed hardware";
        if (!detailKey || detailKey > 57)
            return {};
        auto b = keys.resolve(detailKey, static_cast<keypad::Mode>(mode));
        return "KEY" + std::to_string(detailKey) + " / " + b.label + " : " +
               (b.command[0]     ? b.command
                : detailKey <= 4 ? "Latched mode switch"
                                 : "Unassigned");
    }
    unsigned detailPages(const ShellGeometry &g, const keypad::KeyModes &keys) const {
        return pageCount(detailLines(g, keys), lineCapacity(g));
    }
    void move(int delta, const ShellGeometry &g, const keypad::KeyModes &keys) {
        (void)keys;
        const int last = int(pages(g)) - 1;
        const int next = std::clamp(int(page) + delta, 0, last);
        page = unsigned(next);
        detailKey = detailPage = 0;
    }
    // Return true for BACK to Settings; the footer never contains controls.
    bool touch(int x, int y, const ShellGeometry &g, const keypad::KeyModes &keys) {
        if (x < 0 || x >= g.width || y < g.top || y >= g.height - g.footer)
            return false;
        if (y < g.top + 22) {
            mode = std::min(4u, unsigned(std::max(0, x)) * 5u / unsigned(g.width));
            page = detailKey = detailPage = 0;
            return false;
        }
        const int navTop = g.historyNavigationTop();
        if (y >= navTop) {
            if (backControl(g).contains(x, y)) {
                if (detailKey) {
                    detailKey = detailPage = 0;
                    return false;
                }
                return true;
            }
            if (previousControl(g).contains(x, y) && page > 0)
                move(-1, g, keys);
            else if (nextControl(g).contains(x, y) && page + 1 < pages(g))
                move(1, g, keys);
            return false;
        }
        if (detailKey && y >= navTop - 22 && x >= split(g)) {
            const unsigned count = detailPages(g, keys);
            if (x < g.width - 56) {
                if (detailPage > 0)
                    --detailPage;
            } else if (detailPage + 1 < count) {
                ++detailPage;
            }
            return false;
        }
        if (y < g.top + 46 || x >= split(g))
            return false;
        for (const auto &position : keypad::keyLayout) {
            if (position.row < page * rows(g) || position.row >= (page + 1) * rows(g))
                continue;
            const auto r = keyRect(position, g, page);
            if (x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h) {
                detailKey = position.key;
                detailPage = 0;
                return false;
            }
        }
        return false;
    }

    template <class Canvas>
    void paint(Canvas &c, const CalculatorShell &shell, const keypad::KeyModes &keys) {
        const auto &g = shell.geometry;
        const auto p = shell.colors();
        c.fillScreen(p.background);
        shell.chrome(c);
        for (unsigned i = 0; i < 5; ++i) {
            int x = int(i) * g.width / 5, w = int(i + 1) * g.width / 5 - x;
            paintTab(c, x + 2, g.top, w - 4, 21, mode == i, p);
            const char *names[] = {"NORMAL", "SHIFT", "ALPHA", "KEY3", "KEY4"};
            c.label(x + (w - int(std::char_traits<char>::length(names[i])) * 6) / 2, g.top + 7,
                    names[i], mode == i ? p.accent : p.muted);
        }
        c.label(12, g.top + 29, keys.loadStatus.substr(0, std::max(1, (g.width - 24) / 6)),
                p.muted);

        const int left = split(g), contentTop = g.top + 46, navTop = g.historyNavigationTop();
        c.fillRect(left, contentTop, g.width - left, navTop - contentTop, p.panel);
        for (const auto &position : keypad::keyLayout) {
            if (position.row < page * rows(g) || position.row >= (page + 1) * rows(g))
                continue;
            const auto r = keyRect(position, g, page);
            const bool selected = detailKey == position.key;
            const auto outer = selected ? p.accent : p.border,
                       inner = selected ? p.selection : p.raised;
            c.fillRoundRect(r.x, r.y, r.w, r.h, 3, outer);
            c.fillRoundRect(r.x + 2, r.y + 2, r.w - 4, r.h - 4, 2, inner);
            const std::string legend =
                position.key == 65
                    ? "PWR"
                    : faceLabel(keys.resolve(position.key, static_cast<keypad::Mode>(mode)).label);
            c.label(r.x + (r.w - int(legend.size()) * 6) / 2, r.y + 8, legend,
                    selected ? p.accent : p.text);
        }

        if (detailKey) {
            const auto lines = detailLines(g, keys);
            const int capacity = lineCapacity(g);
            const auto count = pageCount(lines, capacity);
            const std::size_t begin = std::size_t(detailPage) * std::size_t(capacity);
            for (int row = 0; row < capacity && begin + row < lines.size(); ++row)
                c.label(left + 6, contentTop + 4 + row * 14, lines[begin + row], p.text);
            const int arrowY = navTop - 17;
            const bool hasPrev = detailPage > 0, hasNext = detailPage + 1 < count;
            c.label(left + 8, arrowY, "<", hasPrev ? p.accent : p.disabled);
            c.label(left + 28, arrowY, std::to_string(detailPage + 1) + "/" + std::to_string(count),
                    p.muted);
            c.label(g.width - 18, arrowY, ">", hasNext ? p.accent : p.disabled);
        }

        paintBackControl(c, g, p);
        paintPageControls(c, g, p, page, pages(g));
    }

  private:
    struct Rect {
        int x, y, w, h;
    };
    static Rect keyRect(const keypad::KeyPosition &position, const ShellGeometry &g,
                        unsigned currentPage) {
        constexpr int buttonWidth = 28, powerWidth = 32, buttonHeight = 26;
        const int left = 18, right = split(g) - 18;
        const int center = left + int(position.x) * (right - left) / 1000;
        const int width = position.key == 65 ? powerWidth : buttonWidth;
        const int localRow = int(position.row) - int(currentPage * rows(g));
        return {center - width / 2, g.top + 46 + localRow * 28 + 1, width, buttonHeight};
    }
    int lineCapacity(const ShellGeometry &g) const {
        return std::max(1, (g.historyNavigationTop() - (g.top + 46) - 24) / 14);
    }
    static unsigned pageCount(const std::vector<std::string> &lines, int capacity) {
        return std::max(
            1u, unsigned((lines.size() + std::size_t(capacity) - 1) / std::size_t(capacity)));
    }
    std::vector<std::string> detailLines(const ShellGeometry &g,
                                         const keypad::KeyModes &keys) const {
        const int width = columns(g);
        std::vector<std::string> lines;
        auto appendWrapped = [&](const std::string &text) {
            if (text.empty()) {
                lines.emplace_back();
                return;
            }
            for (std::size_t offset = 0; offset < text.size(); offset += std::size_t(width))
                lines.push_back(text.substr(offset, std::size_t(width)));
        };
        if (detailKey == 65) {
            appendWrapped("KEY65 / PWR");
            appendWrapped("command: Fixed hardware");
            return lines;
        }
        if (!detailKey || detailKey > 57)
            return lines;
        auto b = keys.resolve(detailKey, static_cast<keypad::Mode>(mode));
        appendWrapped("KEY" + std::to_string(detailKey));
        appendWrapped("label: " + std::string(b.label));
        if (mode >= unsigned(keypad::Mode::Custom1) && keypad::fixedCoreKey(detailKey))
            appendWrapped("Fixed core control");
        const std::string command = b.command[0]     ? b.command
                                    : detailKey <= 4 ? "Latched mode switch"
                                                     : "Unassigned";
        appendWrapped("command: " + command);
        return lines;
    }
};
} // namespace dentaku::ui
