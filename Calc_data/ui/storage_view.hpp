#pragma once

#include "calculator_shell.hpp"
#include "control_style.hpp"
#include <algorithm>
#include <cstdint>
#include <string>

namespace dentaku::ui {

enum class StorageAction { None, SelectSd, SelectInternal, Initialize, Back };

class StorageView {
  public:
    void resetFocus() {
        focusInitialized_ = false;
    }
    std::size_t selectedRow() const {
        return selectedRow_;
    }

    void move(int delta) {
        selectedRow_ =
            static_cast<std::size_t>(std::clamp(static_cast<int>(selectedRow_) + delta, 0, 2));
        focusInitialized_ = true;
    }

    StorageAction activate(const CalculatorShell &shell, bool usbOwned, bool needsInit) {
        initializeFocus(shell);
        return actionForSelection(shell, usbOwned, needsInit);
    }

    // Returns None for touches outside the rows or for the disabled initialize
    // action. The host can still consume a disabled row touch using rowAt().
    StorageAction touch(const CalculatorShell &shell, int x, int y, bool usbOwned, bool needsInit) {
        initializeFocus(shell);
        if (backControl(shell.geometry).contains(x, y))
            return StorageAction::Back;
        const int row = rowAt(shell.geometry, x, y);
        if (row < 0)
            return StorageAction::None;
        selectedRow_ = static_cast<std::size_t>(row);
        return actionForSelection(shell, usbOwned, needsInit);
    }

    int rowAt(const ShellGeometry &geometry, int x, int y) const {
        if (x < 0 || x >= geometry.width)
            return -1;
        const int step = rowStep(geometry);
        const int top = listTop(geometry);
        if (y < top)
            return -1;
        const int row = (y - top) / step;
        if (row < 0 || row >= 3 || y >= top + row * step + rowHeight(geometry))
            return -1;
        return row;
    }

    template <class Canvas>
    void paint(Canvas &canvas, const CalculatorShell &shell, bool mounted, bool usbOwned,
               bool needsInit, std::uint64_t capacityBytes, const std::string &status) const {
        initializeFocus(shell);
        const auto colors = shell.colors();
        const auto &g = shell.geometry;
        const bool largeLabels = g.height >= 300;
        const int labelCell = largeLabels ? 7 : 6;
        const auto drawLabel = [&](int x, int y, const std::string &text, uint16_t color) {
            if (largeLabels)
                canvas.text(x, y, text, color, 14);
            else
                canvas.label(x, y, text, color);
        };
        canvas.fillScreen(colors.background);
        shell.chrome(canvas, false);

        const int infoY = g.top + 4;
        canvas.fillRoundRect(8, infoY, g.width - 16, 36, 6, colors.panel);
        const char *state = usbOwned ? "PC owns drive" : mounted ? "Ready" : "Unavailable";
        const uint16_t stateColor = usbOwned  ? colors.warning
                                    : mounted ? colors.positive
                                              : colors.danger;
        drawLabel(16, infoY + 5, state, stateColor);
        const std::string capacity = capacityBytes ? capacityLabel(capacityBytes) : std::string();
        if (!capacity.empty()) {
            canvas.label(g.width - 16 - int(capacity.size()) * 6, infoY + 21, capacity,
                         colors.muted);
        }

        const char *labels[] = {"MicroSD", "Internal flash", "Initialize blank drive"};
        const bool initializeEnabled = shell.internalStorage && needsInit && !usbOwned;
        const int step = rowStep(g), top = listTop(g), height = rowHeight(g);
        for (int row = 0; row < 3; ++row) {
            const int y = top + row * step;
            const bool active = selectedRow_ == static_cast<std::size_t>(row);
            const bool enabled = row != 2 || initializeEnabled;
            paintListRow(canvas, 8, y, g.width - 16, height, active, colors, enabled);
            const uint16_t ink = enabled ? colors.text : colors.disabled;
            drawLabel(18, y + (largeLabels ? 7 : 6), labels[row], ink);

            std::string value;
            if (row == 0 && !shell.internalStorage)
                value = usbOwned ? "PC owns drive" : mounted ? "Ready" : "Unavailable";
            else if (row == 1 && shell.internalStorage)
                value = usbOwned ? "PC owns drive" : mounted ? "Ready" : "Unavailable";
            else if (row == 2)
                value = initializeEnabled ? "OPEN" : "Unavailable";
            if (!value.empty())
                drawLabel(g.width - 16 - int(value.size()) * labelCell, y + (largeLabels ? 7 : 6),
                          value, row == 2 && !initializeEnabled ? colors.disabled : stateColor);

            if (row < 2) {
                const char *hint = row == 0 ? "Removable storage" : "Built-in storage";
                drawLabel(18, y + (largeLabels ? 29 : 16), hint, colors.muted);
            } else {
                const char *hint =
                    initializeEnabled ? "Prepare an empty drive" : "Internal drive only";
                drawLabel(18, y + (largeLabels ? 29 : 16), hint,
                          enabled ? colors.muted : colors.disabled);
            }
        }

        if (!status.empty() && status != state) {
            const int statusY = actionBarTop(g) - 14;
            canvas.label(
                16, statusY,
                status.substr(0, static_cast<std::size_t>(std::max(1, (g.width - 32) / 6))),
                colors.muted);
        }
        paintBackControl(canvas, g, colors);
    }

  private:
    mutable std::size_t selectedRow_ = 0;
    mutable bool focusInitialized_ = false;

    void initializeFocus(const CalculatorShell &shell) const {
        if (focusInitialized_)
            return;
        selectedRow_ = shell.internalStorage ? 1u : 0u;
        focusInitialized_ = true;
    }

    StorageAction actionForSelection(const CalculatorShell &shell, bool usbOwned,
                                     bool needsInit) const {
        if (selectedRow_ == 0)
            return StorageAction::SelectSd;
        if (selectedRow_ == 1)
            return StorageAction::SelectInternal;
        return shell.internalStorage && needsInit && !usbOwned ? StorageAction::Initialize
                                                               : StorageAction::None;
    }

    static int listTop(const ShellGeometry &g) {
        return g.top + 44;
    }
    static int rowStep(const ShellGeometry &g) {
        return std::max(1, (actionBarTop(g) - listTop(g) - 24) / 3);
    }
    static int rowHeight(const ShellGeometry &g) {
        return std::max(1, rowStep(g) - 5);
    }

    static std::string capacityLabel(std::uint64_t bytes) {
        constexpr std::uint64_t kib = 1024, mib = kib * 1024, gib = mib * 1024;
        if (bytes >= gib)
            return std::to_string(bytes / gib) + " GiB";
        if (bytes >= mib)
            return std::to_string(bytes / mib) + " MiB";
        if (bytes >= kib)
            return std::to_string(bytes / kib) + " KiB";
        return std::to_string(bytes) + " B";
    }
};

} // namespace dentaku::ui
