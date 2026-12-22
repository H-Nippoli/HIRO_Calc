#pragma once
#include <algorithm>
#include <string>
namespace dentaku::ui {
struct ControlRect {
    int x, y, w, h;
    bool contains(int px, int py) const {
        return px >= x && px < x + w && py >= y && py < y + h;
    }
};
template <class Canvas, class Colors>
void paintDialogPanel(Canvas &c, ControlRect r, const Colors &p, bool danger = false) {
    c.fillRect(r.x, r.y, r.w, r.h, p.panel);
    c.drawRect(r.x, r.y, r.w, r.h, danger ? p.danger : p.border);
}
template <class Geometry> int actionBarTop(const Geometry &g) {
    return g.height - g.footer - 28;
}
template <class Geometry> ControlRect backControl(const Geometry &g) {
    return {6, actionBarTop(g), 58, 22};
}
template <class Geometry> ControlRect previousControl(const Geometry &g) {
    return {g.width - 112, actionBarTop(g), 50, 22};
}
template <class Geometry> ControlRect nextControl(const Geometry &g) {
    return {g.width - 56, actionBarTop(g), 50, 22};
}
template <class Canvas, class Colors>
void paintButton(Canvas &c, ControlRect r, const std::string &label, const Colors &p,
                 bool enabled = true, bool primary = false) {
    c.fillRoundRect(r.x, r.y, r.w, r.h, 4, enabled ? (primary ? p.selection : p.raised) : p.panel);
    const auto text = label.substr(0, std::max(0, (r.w - 4) / 6));
    c.label(r.x + (r.w - int(text.size()) * 6) / 2, r.y + (r.h - 8) / 2, text,
            enabled ? (primary ? p.accent : p.text) : p.disabled);
}
template <class Canvas, class Geometry, class Colors>
void paintBackControl(Canvas &c, const Geometry &g, const Colors &p) {
    paintButton(c, backControl(g), "BACK", p);
}
template <class Canvas, class Geometry, class Colors>
void paintPageControls(Canvas &c, const Geometry &g, const Colors &p, unsigned page,
                       unsigned count) {
    paintButton(c, previousControl(g), "PREV", p, page > 0);
    paintButton(c, nextControl(g), "NEXT", p, page + 1 < count);
    const auto text = std::to_string(page + 1) + "/" + std::to_string(std::max(1u, count));
    c.label(72, actionBarTop(g) + 7, text, p.muted);
}
// Paint only: callers retain their existing layout and input hit boxes.
template <class Canvas, class Colors>
void paintListRow(Canvas &c, int x, int y, int width, int height, bool selected, const Colors &p,
                  bool enabled = true) {
    c.fillRoundRect(x, y, width, height, 6, selected ? p.selection : p.panel);
    if (selected && height > 8)
        c.fillRoundRect(x + 1, y + 4, 3, height - 8, 1, enabled ? p.accent : p.disabled);
}
template <class Canvas, class Colors>
void paintTab(Canvas &c, int x, int y, int width, int height, bool selected, const Colors &p) {
    c.fillRoundRect(x, y, width, height, 4, selected ? p.selection : p.panel);
    if (selected)
        c.fillRect(x, y + height - 2, width, 2, p.accent);
}
template <class Canvas, class Colors>
void paintActionLabel(Canvas &c, int x, int y, const std::string &text, const Colors &p,
                      bool enabled = true, bool warning = false) {
    c.fillRoundRect(x - 5, y - 6, int(text.size()) * 6 + 12, 20, 4, enabled ? p.raised : p.panel);
    c.label(x, y, text, enabled ? (warning ? p.warning : p.accent) : p.disabled);
}
} // namespace dentaku::ui
