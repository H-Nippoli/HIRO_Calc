#pragma once

#include "calculator_shell.hpp"
#include "control_style.hpp"
#include <algorithm>
#include <string>
#include <vector>

namespace dentaku::ui {

enum class BatteryDebugAction {
    None,
    PreviewIdle,
    ToggleLogging,
    ExportLog,
    ClearLog,
    CurrentDown,
    CurrentUp,
    ToggleCharging,
    Back,
    ConfirmApply
};

class BatteryDebugView {
  public:
    using Action = BatteryDebugAction;
    std::vector<std::string> statusLines;
    std::vector<std::string> logLines;
    unsigned currentMa = 300;
    bool logging = false;
    bool chargingRequested = false;
    std::string message;
    bool confirming = false;

    template <class Canvas> void page(Canvas &c, const ShellGeometry &g, const Palette &p) const {
        const char *tabs[] = {"STATUS", "LOG", "CHARGE"};
        const int tabY = g.top, tabH = 26, tabW = std::max(1, g.width / 3);
        for (int i = 0; i < 3; ++i) {
            const int x = i * tabW;
            paintTab(c, x, tabY, i == 2 ? g.width - x : tabW, tabH, tab_ == i, p);
            c.label(x + 8, tabY + 9, tabs[i], tab_ == i ? p.accent : p.muted);
        }
        if (confirming) {
            const int y = tabY + tabH + 8;
            const int h = std::min(74, std::max(24, g.height - g.footer - y));
            paintDialogPanel(c, {12, y, g.width - 24, h}, p);
            c.label(22, y + 6, "Apply charge settings?", p.warning);
            c.label(22, y + 20, "EXE: APPLY  BACK/AC: CANCEL", p.text);
            if (y + 38 + 8 <= g.height - g.footer)
                c.label(22, y + 38, "No hardware action until confirmed", p.muted);
            paintBackControl(c, g, p);
            return;
        }
        const int top = tabY + tabH + 5;
        const int messageChars = std::max(1, (g.width - 32) / 6);
        const int messageLines =
            message.empty() ? 0
                            : std::max(1, int((message.size() + messageChars - 1) / messageChars));
        const int messageHeight =
            std::min(messageLines, std::min(3, std::max(1, (actionBarTop(g) - top - 8) / 9))) * 9;
        const int bottom = actionBarTop(g) - messageHeight - (message.empty() ? 0 : 4);
        const int rowH = g.height >= 300 ? 30 : 24;
        const int visible = std::max(1, (bottom - top) / rowH);
        const int count = rowCount();
        int start =
            selected_ >= static_cast<std::size_t>(visible) ? int(selected_) - visible + 1 : 0;
        for (int i = start; i < count && i < start + visible; ++i) {
            const int y = top + (i - start) * rowH;
            if (static_cast<std::size_t>(i) == selected_)
                c.fillRoundRect(8, y, g.width - 16, rowH - 2, 4, p.selection);
            c.label(16, y + 5, bounded(rowText(i), std::max(1, (g.width - 32) / 6)),
                    static_cast<std::size_t>(i) == selected_ ? p.text : p.muted);
            if (tab_ == 2 && i == 1) {
                c.fillRoundRect(g.width - 92, y + 2, 34, rowH - 6, 3, p.raised);
                c.fillRoundRect(g.width - 50, y + 2, 34, rowH - 6, 3, p.raised);
                c.label(g.width - 82, y + 7, "-", p.accent);
                c.label(g.width - 40, y + 7, "+", p.accent);
            }
        }
        if (count > visible) {
            const int trackHeight = visible * rowH - 2;
            const int thumbHeight =
                std::min(trackHeight, std::max(12, trackHeight * visible / count));
            const int thumbY = top + (trackHeight - thumbHeight) * start / (count - visible);
            c.fillRoundRect(g.width - 6, top, 4, trackHeight, 2, p.border);
            c.fillRoundRect(g.width - 6, thumbY, 4, thumbHeight, 2, p.accent);
        }
        if (!message.empty()) {
            const auto lines = wrap(message, messageChars,
                                    std::min(3, std::max(1, (actionBarTop(g) - top - 8) / 9)));
            const int firstY = actionBarTop(g) - static_cast<int>(lines.size()) * 9;
            for (std::size_t i = 0; i < lines.size(); ++i)
                c.label(16, firstY + static_cast<int>(i) * 9, lines[i], p.warning);
        }
        paintBackControl(c, g, p);
    }

    Action key(const std::string &k) {
        if (confirming) {
            if (k == "BACK" || k == "AC") {
                confirming = false;
                return Action::None;
            }
            if (k == "EXE") {
                confirming = false;
                return Action::ConfirmApply;
            }
            return Action::None;
        }
        if (k == "LEFT") {
            setTab(tab_ - 1);
            return Action::None;
        }
        if (k == "RIGHT") {
            setTab(tab_ + 1);
            return Action::None;
        }
        if (k == "UP") {
            move(-1);
            return Action::None;
        }
        if (k == "DOWN") {
            move(1);
            return Action::None;
        }
        if (tab_ == 2 && selected_ == 1 && k == "-")
            return Action::CurrentDown;
        if (tab_ == 2 && selected_ == 1 && k == "+")
            return Action::CurrentUp;
        if (k == "BACK" || k == "AC")
            return Action::Back;
        if (k == "EXE")
            return activate();
        return Action::None;
    }

    Action touch(int x, int y, const ShellGeometry &g) {
        if (confirming) {
            if (backControl(g).contains(x, y))
                confirming = false;
            return Action::None;
        }
        if (x < 0 || x >= g.width || y < 0 || y >= g.height)
            return Action::None;
        if (backControl(g).contains(x, y))
            return Action::Back;
        if (y >= g.top && y < g.top + 26) {
            setTab(std::min(2, (x * 3) / std::max(1, g.width)));
            return Action::None;
        }
        const int top = g.top + 31, rowH = g.height >= 300 ? 30 : 24;
        const int messageChars = std::max(1, (g.width - 32) / 6);
        const int messageLines =
            message.empty() ? 0
                            : std::max(1, int((message.size() + messageChars - 1) / messageChars));
        const int messageHeight =
            std::min(messageLines, std::min(3, std::max(1, (actionBarTop(g) - top - 8) / 9))) * 9;
        const int bottom = actionBarTop(g) - messageHeight - (message.empty() ? 0 : 4);
        const int visible = std::max(1, (bottom - top) / rowH);
        const int start =
            selected_ >= static_cast<std::size_t>(visible) ? int(selected_) - visible + 1 : 0;
        // The scroll indicator must never activate the adjacent settings/log row.
        if (rowCount() > visible && x >= g.width - 8 && y >= top && y < bottom)
            return Action::None;
        if (tab_ == 2 && y >= top + (1 - start) * rowH && y < top + (2 - start) * rowH) {
            selected_ = 1;
            if (x >= g.width - 92 && x < g.width - 58)
                return Action::CurrentDown;
            if (x >= g.width - 50 && x < g.width - 16)
                return Action::CurrentUp;
        }
        const int rowTop = g.top + 31;
        const int row = (y - rowTop) / rowH;
        if (y < rowTop || y >= bottom || row < 0 || row >= visible)
            return Action::None;
        const int index = start + row;
        if (index >= rowCount())
            return Action::None;
        selected_ = static_cast<std::size_t>(index);
        return activate();
    }

  private:
    int tab_ = 0;
    std::size_t selected_ = 0;
    static std::string bounded(const std::string &s, int maxChars) {
        if (s.size() <= static_cast<std::size_t>(maxChars))
            return s;
        if (maxChars <= 3)
            return s.substr(0, static_cast<std::size_t>(maxChars));
        return s.substr(0, static_cast<std::size_t>(maxChars - 3)) + "...";
    }
    static std::vector<std::string> wrap(const std::string &s, int width, int maxLines) {
        std::vector<std::string> out;
        for (std::size_t pos = 0; pos < s.size() && static_cast<int>(out.size()) < maxLines;
             pos += static_cast<std::size_t>(width))
            out.push_back(s.substr(pos, static_cast<std::size_t>(width)));
        if (s.empty())
            return out;
        if (static_cast<std::size_t>(maxLines) * static_cast<std::size_t>(width) < s.size() &&
            !out.empty()) {
            auto &last = out.back();
            if (width >= 3)
                last = last.substr(0, static_cast<std::size_t>(width - 3)) + "...";
        }
        return out;
    }
    int rowCount() const {
        if (tab_ == 0)
            return 1 + static_cast<int>(statusLines.size());
        if (tab_ == 1)
            return static_cast<int>(logLines.size()) + 3;
        return 3;
    }
    void setTab(int tab) {
        tab_ = std::clamp(tab, 0, 2);
        selected_ = 0;
    }
    void move(int d) {
        if (rowCount() <= 0) {
            selected_ = 0;
            return;
        }
        selected_ = static_cast<std::size_t>(std::clamp(int(selected_) + d, 0, rowCount() - 1));
    }
    std::string rowText(int i) const {
        if (tab_ == 0)
            return i == 0 ? "Preview idle GIF" : statusLines[i - 1];
        if (tab_ == 1) {
            const char *rows[] = {"Logging", "Export log", "Clear log"};
            if (i == 0)
                return std::string(rows[i]) + (logging ? "  ON" : "  OFF");
            if (i < 3)
                return rows[i];
            if (i < 3 + static_cast<int>(logLines.size()))
                return logLines[i - 3];
            return std::string();
        }
        if (i == 0)
            return std::string("Charge request: ") + (chargingRequested ? "ON" : "OFF");
        if (i == 1)
            return std::string("Setpoint: ") + std::to_string(currentMa) + " mA";
        if (i == 2)
            return "APPLY";
        return std::string();
    }
    Action activate() {
        if (tab_ == 0)
            return selected_ == 0 ? Action::PreviewIdle : Action::None;
        if (tab_ == 1) {
            switch (selected_) {
            case 0:
                logging = !logging;
                return Action::ToggleLogging;
            case 1:
                return Action::ExportLog;
            case 2:
                return Action::ClearLog;
            default:
                return Action::None;
            }
        }
        switch (selected_) {
        case 0:
            chargingRequested = !chargingRequested;
            return Action::ToggleCharging;
        case 1:
            return Action::None;
        case 2:
            confirming = true;
            return Action::None;
        default:
            return Action::None;
        }
    }
};

} // namespace dentaku::ui
