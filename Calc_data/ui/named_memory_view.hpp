#pragma once

#include "calculator_shell.hpp"
#include "control_style.hpp"
#include "core/memory/named_memory.hpp"
#include "core/greek_letters.hpp"
#include <algorithm>
#include <string>
#include <vector>

namespace dentaku::ui {

class NamedMemoryView {
  public:
    enum class Action { None, Save, Delete, Back };
    static constexpr std::size_t maxExpression = 384;
    static constexpr std::size_t maxName = 24;

    std::string originalName, name, expression, error;
    bool editing = false;

    void open(const memory::NamedMemory &source) {
        entries_ = source.entries();
        selection_ = 0;
        width_ = dentaku::config::width;
        editing = false;
        confirmingDelete_ = false;
        name.clear();
        expression.clear();
        originalName.clear();
        error.clear();
    }

    Action key(const std::string &keyName) {
        if (keyName == "HOME") {
            editing = false;
            confirmingDelete_ = false;
            return Action::Back;
        }
        if (editing) {
            if (keyName == "BACK") {
                editing = false;
                error.clear();
            } else if (keyName == "EXE") {
                if (name.empty() || expression.empty())
                    error = "Name and expression required";
                else
                    return Action::Save;
            } else if (keyName == "UP" || keyName == "DOWN") {
                field_ = field_ == Field::Name ? Field::Expression : Field::Name;
            } else if (keyName == "LEFT") {
                auto &cursor = field_ == Field::Name ? nameCursor_ : cursor_;
                cursor =
                    language::previousUtf8Offset(field_ == Field::Name ? name : expression, cursor);
                ensureCursorVisible(width_);
            } else if (keyName == "RIGHT") {
                auto &cursor = field_ == Field::Name ? nameCursor_ : cursor_;
                const auto &value = field_ == Field::Name ? name : expression;
                cursor = language::nextUtf8Offset(value, cursor);
                ensureCursorVisible(width_);
            } else if (keyName == "DEL") {
                auto &value = field_ == Field::Name ? name : expression;
                auto &cursor = field_ == Field::Name ? nameCursor_ : cursor_;
                if (cursor && !value.empty()) {
                    const auto previous = language::previousUtf8Offset(value, cursor);
                    value.erase(previous, cursor - previous);
                    cursor = previous;
                }
            } else if (keyName == "AC") {
                if (field_ == Field::Name) {
                    name.clear();
                    nameCursor_ = 0;
                } else {
                    expression.clear();
                    cursor_ = 0;
                    expressionScroll_ = 0;
                }
            }
            return Action::None;
        }
        if (confirmingDelete_) {
            if (keyName == "EXE") {
                confirmingDelete_ = false;
                originalName = name = entries_[selection_].name;
                return Action::Delete;
            }
            if (keyName == "BACK" || keyName == "DEL")
                confirmingDelete_ = false;
            return Action::None;
        }
        if (keyName == "BACK")
            return Action::Back;
        if (keyName == "UP")
            selection_ = selection_ ? selection_ - 1 : 0;
        else if (keyName == "DOWN")
            selection_ = std::min(selection_ + 1, entries_.size());
        else if (keyName == "EXE") {
            if (selection_ == entries_.size())
                beginEdit(true);
            else
                beginEdit(false);
        } else if (keyName == "ALPHA" || keyName == "NEW")
            beginEdit(true);
        else if (keyName == "EDIT" && selection_ < entries_.size())
            beginEdit(false);
        else if (keyName == "DEL" && selection_ < entries_.size())
            confirmingDelete_ = true;
        else if (keyName == "PREV")
            movePage(-1);
        else if (keyName == "NEXT")
            movePage(1);
        return Action::None;
    }

    void text(const std::string &value) {
        if (!editing || value.empty())
            return;
        if (field_ == Field::Name) {
            const auto available = maxName - std::min(maxName, name.size());
            const auto accepted = value.substr(0, utf8Prefix(value, available));
            name.insert(nameCursor_, accepted);
            nameCursor_ += accepted.size();
            return;
        }
        const auto available = maxExpression - std::min(maxExpression, expression.size());
        const auto accepted = value.substr(0, utf8Prefix(value, available));
        expression.insert(cursor_, accepted);
        cursor_ += accepted.size();
        ensureCursorVisible(width_);
    }

    Action touch(int x, int y, const ShellGeometry &g) {
        if (backControl(g).contains(x, y))
            return key("BACK");
        if (editing) {
            width_ = g.width;
            const int saveY = actionBarTop(g) - 24;
            if (y >= saveY && y < saveY + 20 && x >= g.width - 78)
                return name.empty() || expression.empty() ? Action::None : Action::Save;
            const ControlRect nameRect{8, g.top + 17, g.width - 16, 34};
            const ControlRect exprRect{8, g.top + 69, g.width - 16,
                                       std::max(48, actionBarTop(g) - (g.top + 69) - 29)};
            if (exprRect.contains(x, y)) {
                field_ = Field::Expression;
                cursor_ = expression.size();
                ensureCursorVisible(g.width);
            } else if (nameRect.contains(x, y)) {
                field_ = Field::Name;
                nameCursor_ = name.size();
            }
            return Action::None;
        }
        if (confirmingDelete_) {
            return Action::None;
        }
        if (y >= actionBarTop(g) - 25 && y < actionBarTop(g)) {
            if (x < g.width / 3)
                beginEdit(true);
            else if (x < 2 * g.width / 3 && selection_ < entries_.size())
                beginEdit(false);
            else if (selection_ < entries_.size())
                confirmingDelete_ = true;
            return Action::None;
        }
        if (y >= actionBarTop(g)) {
            if (backControl(g).contains(x, y))
                return Action::Back;
            if (previousControl(g).contains(x, y)) {
                movePage(-1);
                return Action::None;
            }
            if (nextControl(g).contains(x, y)) {
                movePage(1);
                return Action::None;
            }
        }
        const int top = g.top + 4;
        const int step = std::max(24, (actionBarTop(g) - top - 28) / int(visibleRows_));
        if (y >= top && y < actionBarTop(g) - 28) {
            const auto row = std::size_t((y - top) / step);
            const auto idx = selection_ / visibleRows_ * visibleRows_ + row;
            if (idx < entries_.size() + 1)
                selection_ = idx;
        }
        return Action::None;
    }

    template <class Canvas> void paint(Canvas &c, const CalculatorShell &shell) const {
        const auto &g = shell.geometry;
        width_ = g.width;
        const auto p = shell.colors();
        c.fillScreen(p.background);
        shell.chrome(c, false);
        if (editing) {
            c.label(12, g.top + 5, "NAME", p.muted);
            paintListRow(c, 8, g.top + 17, g.width - 16, 34, field_ == Field::Name, p);
            c.label(16, g.top + 29, clipped(name, 0, std::size_t((g.width - 32) / 6)), p.text);
            if (field_ == Field::Name)
                c.label(16 + int(utf8Count(name.substr(0, nameCursor_))) * 6, g.top + 29, "|",
                        p.accent);
            c.label(12, g.top + 57, "EXPRESSION", p.muted);
            const int y = g.top + 69;
            const int h = std::max(48, actionBarTop(g) - y - 29);
            paintListRow(c, 8, y, g.width - 16, h, field_ == Field::Expression, p);
            const int capacity = std::max(1, (g.width - 32) / 6);
            c.label(16, y + 9, clipped(expression, expressionScroll_, capacity), p.text);
            if (field_ == Field::Expression && cursor_ >= expressionScroll_ &&
                utf8Count(expression.substr(expressionScroll_, cursor_ - expressionScroll_)) <=
                    std::size_t(capacity))
                c.label(16 + int(utf8Count(expression.substr(expressionScroll_,
                                                             cursor_ - expressionScroll_))) *
                                 6,
                        y + 9, "|", p.accent);
            const int saveY = actionBarTop(g) - 24;
            paintButton(c, {g.width - 76, saveY, 68, 20}, "SAVE", p,
                        !name.empty() && !expression.empty(), true);
            if (!error.empty())
                c.label(12, actionBarTop(g) - 16,
                        error.substr(0, std::size_t(std::max(1, (g.width - 96) / 6))), p.danger);
        } else {
            const int top = g.top + 4;
            const int step = std::max(24, (actionBarTop(g) - top - 28) / int(visibleRows_));
            const std::size_t start = selection_ / visibleRows_ * visibleRows_;
            for (std::size_t row = 0; row < visibleRows_; ++row) {
                const auto idx = start + row;
                if (idx > entries_.size())
                    break;
                const int y = top + int(row) * step;
                paintListRow(c, 8, y, g.width - 16, step - 4, idx == selection_, p);
                if (idx == entries_.size())
                    c.label(16, y + 8, "+ NEW", p.accent);
                else {
                    c.label(16, y + 4,
                            clipped(entries_[idx].name, 0,
                                    std::size_t(std::max(1, (g.width - 32) / 6))),
                            p.text);
                    c.label(16, y + 17,
                            clipped(entries_[idx].expression, 0,
                                    std::size_t(std::max(1, (g.width - 32) / 6))),
                            p.muted);
                }
            }
            if (confirmingDelete_)
                c.label(12, actionBarTop(g) - 16, "EXE: DELETE  BACK: CANCEL", p.warning);
            else {
                const int by = actionBarTop(g) - 24;
                paintButton(c, {8, by, g.width / 3 - 12, 20}, "NEW", p);
                paintButton(c, {g.width / 3 + 2, by, g.width / 3 - 8, 20}, "EDIT", p,
                            selection_ < entries_.size());
                paintButton(c, {2 * g.width / 3 + 2, by, g.width / 3 - 10, 20}, "DELETE", p,
                            selection_ < entries_.size());
            }
        }
        paintBackControl(c, g, p);
        if (!editing)
            paintPageControls(c, g, p, unsigned(selection_ / visibleRows_),
                              unsigned(std::max<std::size_t>(
                                  1, (entries_.size() + 1 + visibleRows_ - 1) / visibleRows_)));
    }

  private:
    enum class Field { Name, Expression };
    std::vector<memory::NamedMemory::Entry> entries_;
    std::size_t selection_ = 0, cursor_ = 0, expressionScroll_ = 0, nameCursor_ = 0;
    Field field_ = Field::Name;
    bool confirmingDelete_ = false;
    mutable int width_ = dentaku::config::width;
    static constexpr std::size_t visibleRows_ = 4;

    static std::size_t utf8Count(const std::string &s) {
        std::size_t count = 0;
        for (std::size_t at = 0; at < s.size(); ++count)
            at = language::nextUtf8Offset(s, at);
        return count;
    }
    static std::size_t utf8Prefix(const std::string &s, std::size_t budget) {
        std::size_t at = 0;
        while (at < s.size()) {
            const auto next = language::nextUtf8Offset(s, at);
            if (next > budget)
                break;
            at = next;
        }
        return at;
    }

    void beginEdit(bool isNew) {
        editing = true;
        confirmingDelete_ = false;
        error.clear();
        originalName = isNew || selection_ >= entries_.size() ? "" : entries_[selection_].name;
        name = originalName;
        expression = isNew || selection_ >= entries_.size() ? "" : entries_[selection_].expression;
        field_ = isNew ? Field::Name : Field::Expression;
        nameCursor_ = name.size();
        cursor_ = expression.size();
        expressionScroll_ = 0;
        ensureCursorVisible(width_);
    }
    void ensureCursorVisible(int width = dentaku::config::width) {
        const auto cap = std::size_t(std::max(1, (width - 32) / 6));
        auto cursorChars = utf8Count(expression.substr(0, cursor_));
        auto scrollChars = utf8Count(expression.substr(0, expressionScroll_));
        if (cursorChars < scrollChars)
            expressionScroll_ = language::previousUtf8Offset(expression, expressionScroll_);
        else if (cursorChars > scrollChars + cap) {
            auto target = cursorChars - cap;
            std::size_t at = 0;
            while (target-- && at < expression.size())
                at = language::nextUtf8Offset(expression, at);
            expressionScroll_ = at;
        }
    }
    void movePage(int direction) {
        const auto total = entries_.size() + 1; // Entries plus NEW.
        const auto currentStart = selection_ / visibleRows_ * visibleRows_;
        if (direction < 0) {
            if (currentStart == 0)
                return;
            selection_ = currentStart - visibleRows_ + selection_ % visibleRows_;
            return;
        }
        const auto nextStart = currentStart + visibleRows_;
        if (nextStart >= total)
            return;
        selection_ = std::min(nextStart + selection_ % visibleRows_, total - 1);
    }
    static std::string clipped(const std::string &s, std::size_t pos, std::size_t max) {
        if (pos >= s.size())
            return {};
        auto end = pos;
        while (end < s.size() && utf8Count(s.substr(pos, end - pos)) < max)
            end = language::nextUtf8Offset(s, end);
        return s.substr(pos, end - pos);
    }
};

} // namespace dentaku::ui
