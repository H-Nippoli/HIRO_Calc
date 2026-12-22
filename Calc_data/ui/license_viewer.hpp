#pragma once
#include "calculator_shell.hpp"
#include "license_text.hpp"
#include "control_style.hpp"
#include <cstring>

namespace dentaku::ui {
// Keep the complete notices in flash. RAM holds only page offsets and one line.
class LicenseViewer {
  public:
    enum class Action { None, Back, Previous, Next };
    std::size_t page = 0;
    void prepare(const ShellGeometry &g) {
        const auto columns = std::max(1, (g.width - 24) / 7),
                   rows = std::max(1, (actionBarTop(g) - g.top - 4) / 16);
        if (columns == columns_ && rows == rows_)
            return;
        columns_ = columns;
        rows_ = rows;
        offsets_ = {0};
        std::size_t position = 0;
        int row = 0;
        while (licenseText[position]) {
            position = nextLine(position).second;
            if (++row == rows_ && licenseText[position]) {
                offsets_.push_back(position);
                row = 0;
            }
        }
        page = std::min(page, offsets_.size() - 1);
    }
    void move(int delta, const ShellGeometry &g) {
        prepare(g);
        page = std::clamp(int(page) + delta, 0, int(offsets_.size()) - 1);
    }
    std::size_t pages() const {
        return offsets_.size();
    }
    Action touch(int x, int y, const ShellGeometry &g) {
        prepare(g);
        if (backControl(g).contains(x, y))
            return Action::Back;
        if (previousControl(g).contains(x, y)) {
            if (page == 0)
                return Action::None;
            move(-1, g);
            return Action::Previous;
        }
        if (nextControl(g).contains(x, y)) {
            if (page + 1 >= pages())
                return Action::None;
            move(1, g);
            return Action::Next;
        }
        return Action::None;
    }
    static std::string displayLine(const char *data, std::size_t length) {
        std::string out;
        out.reserve(length);
        for (std::size_t i = 0; i < length; ++i) {
            // The Newlib copyright contains Swedish o-umlaut. Preserve the
            // original UTF-8 notice in flash and render its CP437 glyph.
            if (static_cast<unsigned char>(data[i]) == 0xc3 && i + 1 < length &&
                static_cast<unsigned char>(data[i + 1]) == 0xb6) {
                out += char(0x94);
                ++i;
            } else
                out += data[i];
        }
        return out;
    }
    template <class Canvas> void paint(Canvas &c, const CalculatorShell &shell) {
        const auto &g = shell.geometry;
        prepare(g);
        auto colors = shell.colors();
        c.fillScreen(colors.background);
        auto position = offsets_[page];
        for (int row = 0; row < rows_ && licenseText[position]; ++row) {
            auto line = nextLine(position);
            c.text(12, g.top + row * 16, displayLine(licenseText + position, line.first - position),
                   colors.text, 14);
            position = line.second;
        }
        shell.chrome(c);
        paintBackControl(c, g, colors);
        paintPageControls(c, g, colors, static_cast<unsigned>(page),
                          static_cast<unsigned>(pages()));
        c.fillRect(0, g.height - g.footer, g.width, g.footer, colors.background);
    }

  private:
    int columns_ = 0, rows_ = 0;
    std::vector<std::size_t> offsets_;
    std::pair<std::size_t, std::size_t> nextLine(std::size_t position) const {
        auto end = position;
        int characters = 0;
        while (licenseText[end] && licenseText[end] != '\n' && characters < columns_) {
            if (static_cast<unsigned char>(licenseText[end]) == 0xc3 &&
                static_cast<unsigned char>(licenseText[end + 1]) == 0xb6)
                end += 2;
            else
                ++end;
            ++characters;
        }
        return {end, end + (licenseText[end] == '\n')};
    }
};
} // namespace dentaku::ui
