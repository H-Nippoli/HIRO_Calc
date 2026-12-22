#pragma once
#include "calculator_shell.hpp"
#include <array>
#include <functional>
#include <sstream>
#include <stdexcept>

namespace dentaku::ui {
// Bounded, read-only SD reference viewer. Paths are always below /dentaku/science.
class ScienceLibrary {
  public:
    using Reader = std::function<std::string(const std::string &, std::size_t)>;
    struct Entry {
        std::string title, file;
    };
    struct Element {
        unsigned number = 0, period = 0, group = 0;
        std::string symbol, name, weight;
    };
    std::vector<Entry> entries;
    std::vector<std::string> lines;
    std::array<Element, 118> elements{};
    std::size_t selection = 0, page = 0;
    bool document = false, periodic = false;
    std::string error;
    void index(const Reader &read) {
        entries.clear();
        lines.clear();
        document = periodic = false;
        selection = page = 0;
        error.clear();
        try {
            auto text = read("index.txt", 4096);
            ascii(text);
            std::istringstream stream(text);
            std::string line;
            while (std::getline(stream, line)) {
                trim(line);
                if (line.empty() || line[0] == '#')
                    continue;
                auto split = line.find('|');
                if (split == std::string::npos)
                    throw std::runtime_error("Index: title|filename required");
                auto title = line.substr(0, split), file = line.substr(split + 1);
                if (title.empty() || title.size() > 32 || !safeFile(file))
                    throw std::runtime_error("Invalid reference filename/title");
                if (entries.size() >= 24)
                    throw std::length_error("Reference index limit: 24 files");
                entries.push_back({std::move(title), std::move(file)});
            }
            if (entries.empty())
                throw std::runtime_error("Reference index is empty");
        } catch (const std::exception &e) {
            entries.clear();
            error = e.what();
        }
    }
    void open(const Reader &read, unsigned columns) {
        if (entries.empty())
            return;
        lines.clear();
        page = 0;
        error.clear();
        try {
            const auto &entry = entries.at(selection);
            auto text = read(entry.file, config::p4 ? 32768 : 8192);
            ascii(text);
            periodic = entry.file == "periodic.csv";
            if (periodic)
                loadElements(text);
            else {
                std::istringstream stream(text);
                std::string line;
                while (std::getline(stream, line)) {
                    trim(line);
                    do {
                        auto count = std::min<std::size_t>(std::max(1u, columns), line.size());
                        if (lines.size() >= (config::p4 ? 1024 : 512))
                            throw std::length_error("Reference line limit exceeded");
                        lines.push_back(line.substr(0, count));
                        line.erase(0, count);
                    } while (!line.empty());
                }
            }
            document = true;
            selectedElement_ = 0;
        } catch (const std::exception &e) {
            document = periodic = false;
            lines.clear();
            error = e.what();
        }
    }
    void back() {
        document = periodic = false;
        page = 0;
        error.clear();
    }
    void move(int delta, const ShellGeometry &g) {
        if (periodic) {
            selectedElement_ = std::clamp(int(selectedElement_) + delta, 0, 117);
            return;
        }
        if (document) {
            page = std::clamp(int(page) + delta, 0,
                              std::max(0, int((lines.size() + rows(g) - 1) / rows(g)) - 1));
            return;
        }
        if (!entries.empty())
            selection = std::clamp(int(selection) + delta, 0, int(entries.size()) - 1);
    }
    bool touch(int x, int y, const ShellGeometry &g) {
        if (x < 0 || x >= g.width || y < g.top || y >= g.height)
            return false;
        if (backControl(g).contains(x, y)) {
            if (document) {
                back();
                return true;
            }
            return false;
        }
        if (!document && ControlRect{132, actionBarTop(g), 50, 22}.contains(x, y))
            return false; // App owns the SD reload operation.
        if (previousControl(g).contains(x, y) || nextControl(g).contains(x, y)) {
            const int delta = previousControl(g).contains(x, y) ? -1 : 1;
            const bool canMove =
                periodic ? (delta < 0 ? selectedElement_ > 0 : selectedElement_ + 1 < 118)
                : document
                    ? (delta < 0 ? page > 0 : page + 1 < (lines.size() + rows(g) - 1) / rows(g))
                    : (delta < 0 ? selection > 0 : selection + 1 < entries.size());
            if (canMove)
                move(delta * (!document ? menuRows(g) : 1), g);
            return document; // Menu paging redraws in the parent; it must not open a document.
        }
        if (y >= actionBarTop(g))
            return false;
        if (periodic) {
            const int cell = (g.width - 12) / 18;
            for (unsigned i = 0; i < 118; ++i) {
                const auto &e = elements[i];
                auto position = elementPosition(e);
                int left = 6 + position.first * cell, top = g.top + position.second * 14;
                if (x >= left && x < left + cell && y >= top && y < top + 13) {
                    selectedElement_ = i;
                    return true;
                }
            }
        } else if (!document) {
            auto index = selection / std::size_t(menuRows(g)) * menuRows(g) + (y - g.top) / 28;
            if (index < entries.size()) {
                selection = index;
                return true;
            }
        }
        return false;
    }
    template <class Canvas> void paint(Canvas &c, const CalculatorShell &shell) const {
        const auto &g = shell.geometry;
        auto p = shell.colors();
        c.fillScreen(p.background);
        if (!error.empty()) {
            c.label(12, g.top + 12, "SD science reference unavailable", p.warning);
            const auto chars = std::size_t(std::max(1, (g.width - 24) / 6));
            const auto maxLines = std::size_t(std::max(1, (actionBarTop(g) - g.top - 36) / 14));
            for (std::size_t offset = 0, lines = 0; offset < error.size() && lines < maxLines;
                 offset += chars, ++lines)
                c.label(12, g.top + 36 + int(lines) * 14, error.substr(offset, chars), p.text);
        } else if (periodic) {
            const int cell = (g.width - 12) / 18;
            for (unsigned i = 0; i < 118; ++i) {
                const auto &e = elements[i];
                auto position = elementPosition(e);
                int x = 6 + position.first * cell, y = g.top + position.second * 14;
                c.fillRoundRect(x, y, cell - 1, 13, 2,
                                i == selectedElement_ ? p.selection : p.panel);
                c.label(x + (cell - int(e.symbol.size()) * 6) / 2, y + 4, e.symbol,
                        i == selectedElement_ ? p.accent : p.text);
            }
            const auto &e = elements[selectedElement_];
            c.label(12, g.top + 128, std::to_string(e.number) + "  " + e.symbol + "  " + e.name,
                    p.positive);
            c.label(12, g.top + 144,
                    "Period " + std::to_string(e.period) + "  " +
                        (e.group ? "Group " + std::to_string(e.group) : "f block") +
                        (e.weight.empty() ? "" : "  Ar: " + e.weight),
                    p.text);
        } else if (document) {
            c.label(12, g.top + 2, entries[selection].title, p.positive);
            for (int row = 0; row < rows(g); ++row) {
                auto index = page * rows(g) + row;
                if (index >= lines.size())
                    break;
                c.text(12, g.top + 20 + row * 16, lines[index], p.text, 14);
            }
        } else {
            const auto first = selection / menuRows(g) * menuRows(g);
            for (int row = 0; row < menuRows(g); ++row) {
                auto index = first + row;
                if (index >= entries.size())
                    break;
                paintListRow(c, 6, g.top + row * 28, g.width - 12, 25, index == selection, p);
                c.text(12, g.top + row * 28 + 5, entries[index].title, p.text, 14);
            }
        }
        shell.chrome(c, false);
        c.fillRect(0, g.height - g.footer, g.width, g.footer, p.background);
        paintButton(c, backControl(g), "BACK", p);
        if (!document)
            paintButton(c, {132, actionBarTop(g), 50, 22}, "RELOAD", p);
        const unsigned pageNumber = periodic   ? selectedElement_
                                    : document ? unsigned(page)
                                               : unsigned(selection / std::size_t(menuRows(g)));
        const unsigned pageCount = periodic ? 118
                                   : document
                                       ? unsigned((lines.size() + rows(g) - 1) / rows(g))
                                       : unsigned(std::max<std::size_t>(
                                             1, (entries.size() + menuRows(g) - 1) / menuRows(g)));
        paintPageControls(c, g, p, pageNumber, pageCount);
    }

  private:
    unsigned selectedElement_ = 0;
    static int rows(const ShellGeometry &g) {
        return std::max(1, (actionBarTop(g) - g.top - 24) / 16);
    }
    static int menuRows(const ShellGeometry &g) {
        return std::max(1, (actionBarTop(g) - g.top) / 28);
    }
    static void trim(std::string &s) {
        if (!s.empty() && s.back() == '\r')
            s.pop_back();
    }
    static void ascii(const std::string &s) {
        for (unsigned char ch : s)
            if (ch >= 127 || (ch < 32 && ch != '\n' && ch != '\r' && ch != '\t'))
                throw std::runtime_error("Use ASCII text; see SD reference README");
    }
    static bool safeFile(const std::string &s) {
        return !s.empty() && s.size() <= 40 && s.find("..") == std::string::npos &&
               s.find_first_not_of(
                   "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-.") ==
                   std::string::npos;
    }
    static std::pair<int, int> elementPosition(const Element &e) {
        if (e.number >= 57 && e.number <= 71)
            return {int(e.number) - 55, 7};
        if (e.number >= 89 && e.number <= 103)
            return {int(e.number) - 87, 8};
        return {int(e.group) - 1, int(e.period) - 1};
    }
    void loadElements(const std::string &text) {
        std::vector<Element> candidate(118);
        std::array<bool, 118> seen{};
        std::istringstream stream(text);
        std::string line;
        unsigned count = 0;
        while (std::getline(stream, line)) {
            trim(line);
            if (line.empty() || line[0] == '#')
                continue;
            std::istringstream record(line);
            std::array<std::string, 5> fields;
            for (auto &field : fields)
                if (!std::getline(record, field, ','))
                    throw std::runtime_error("periodic.csv requires 5 fields");
            std::string weight, extra;
            std::getline(record, weight, ',');
            if (std::getline(record, extra, ','))
                throw std::runtime_error("Extra periodic field");
            auto integer = [](const std::string &s) {
                std::size_t used = 0;
                auto n = std::stoul(s, &used);
                if (used != s.size() || n > 118)
                    throw std::runtime_error("Invalid periodic integer");
                return unsigned(n);
            };
            Element e{integer(fields[0]), integer(fields[3]), integer(fields[4]),
                      fields[1],          fields[2],          weight};
            const bool f =
                (e.number >= 57 && e.number <= 71) || (e.number >= 89 && e.number <= 103);
            if (!e.number || seen[e.number - 1] || e.period < 1 || e.period > 7 ||
                (!f && (!e.group || e.group > 18)) || (f && e.group != 0) || e.symbol.empty() ||
                e.symbol.size() > 2 || e.name.empty() || e.name.size() > 24 || e.weight.size() > 24)
                throw std::runtime_error("Invalid/duplicate periodic element");
            candidate[e.number - 1] = std::move(e);
            seen[candidate[e.number - 1].number - 1] = true;
            ++count;
        }
        if (count != 118)
            throw std::runtime_error("Periodic table requires elements 1..118");
        for (unsigned i = 0; i < 118; ++i)
            elements[i] = std::move(candidate[i]);
    }
};
} // namespace dentaku::ui
