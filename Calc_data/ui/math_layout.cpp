#include "math_layout.hpp"
#include "core/identifier_names.hpp"
#include "core/greek_letters.hpp"
#include <algorithm>
#include <array>
#include <utility>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <tuple>
#include <cctype>

namespace dentaku::ui {
bool Rect::contains(int px, int py) const {
    return px >= x && py >= y && px < x + width && py < y + height;
}
bool DrawCommand::operator==(const DrawCommand &o) const {
    return std::tie(kind, x, y, x2, y2, fontSize, text, role) ==
           std::tie(o.kind, o.x, o.y, o.x2, o.y2, o.fontSize, o.text, o.role);
}
namespace {
bool identifierFragment(const std::string &text) {
    if (text.empty())
        return false;
    for (std::size_t at = 0; at < text.size();) {
        const auto ch = language::readUtf8(text, at);
        if (!ch.bytes || !(language::isGreekLetter(ch.codepoint) || ch.codepoint == '_' ||
                           (ch.codepoint >= 'a' && ch.codepoint <= 'z') ||
                           (ch.codepoint >= 'A' && ch.codepoint <= 'Z') ||
                           (ch.codepoint >= '0' && ch.codepoint <= '9')))
            return false;
        at += ch.bytes;
    }
    return true;
}
std::size_t characterCount(const std::string &text) {
    std::size_t count = 0;
    for (std::size_t at = 0; at < text.size(); ++count)
        at = language::nextUtf8Offset(text, at);
    return count;
}
void applyRole(MathLayout &layout, MathRole role) {
    for (auto &command : layout.commands)
        if (command.kind != DrawKind::Placeholder)
            command.role = role;
}
std::array<int, 2> binderSlots(const MathBox &box) {
    switch (box.kind) {
    case BoxKind::Summation:
    case BoxKind::Limit:
    case BoxKind::Derivative:
    case BoxKind::PartialDerivative:
    case BoxKind::Integral:
    case BoxKind::DefiniteIntegral:
    case BoxKind::IntegralWithConstant:
        return {1, -1};
    case BoxKind::DoubleIntegral:
        return {1, box.children.size() == 7 ? 4 : 2};
    default:
        return {-1, -1};
    }
}
std::string selectorName(const MathBox &box) {
    if (box.kind == BoxKind::Text)
        return language::canonicalGreekIdentifier(box.text);
    if (box.kind != BoxKind::Row)
        return {};
    std::string name;
    for (const auto &part : box.children) {
        if (part->kind != BoxKind::Text || !identifierFragment(part->text))
            return {};
        name += part->text;
    }
    return language::canonicalGreekIdentifier(name);
}
void signature(const MathBox &box, std::string &key, bool editable, std::size_t maximum) {
    auto prefix = [&](const MathBox &node) {
        if (editable) {
            key += std::to_string(node.id);
            key += ':';
        }
        key += std::to_string(static_cast<int>(node.kind));
        key += ':';
        key += std::to_string(node.text.size());
        key += ':';
        key += node.text;
        key += '[';
    };
    struct Pending {
        const MathBox *box;
        std::size_t next = 0;
    };
    std::vector<Pending> pending{{&box, 0}};
    prefix(box);
    while (!pending.empty()) {
        auto &frame = pending.back();
        if (frame.next == frame.box->children.size()) {
            key += ']';
            pending.pop_back();
            if (!pending.empty())
                key += ';';
            continue;
        }
        // AST depth 64 can produce two display levels per node plus the editor row.
        // Walk on the heap so this allowance does not consume the UI task stack.
        if (pending.size() > maximum)
            throw std::length_error("Layout depth exceeded");
        const auto *child = frame.box->children[frame.next++].get();
        prefix(*child);
        pending.push_back({child, 0});
    }
}
void append(MathLayout &target, MathLayout &source, int x, int y) {
    for (auto &cmd : source.commands) {
        cmd.x += x;
        cmd.x2 += x;
        cmd.y += y;
        cmd.y2 += y;
        target.commands.push_back(std::move(cmd));
    }
    for (auto stop : source.stops) {
        stop.bounds.x += x;
        stop.bounds.y += y;
        target.stops.push_back(stop);
    }
}
void reserveParts(MathLayout &target, const std::vector<MathLayout> &parts,
                  std::size_t extraCommands = 0, std::size_t extraStops = 0) {
    for (const auto &part : parts) {
        extraCommands += part.commands.size();
        extraStops += part.stops.size();
    }
    target.commands.reserve(extraCommands);
    target.stops.reserve(extraStops);
}
MathLayout textLayout(const std::string &text, int size) {
    MathLayout result;
    result.width = static_cast<int>(characterCount(text)) * (size / 2);
    result.height = size;
    result.baseline = size * 3 / 4;
    const int cell = size / 2;
    std::size_t begin = 0;
    int glyphIndex = 0;
    for (std::size_t i = 0; i <= text.size();) {
        const bool end = i == text.size();
        const auto ch = end ? language::Utf8Character{} : language::readUtf8(text, i);
        if (!end && (!ch.bytes || ch.codepoint != '*')) {
            i += ch.bytes ? ch.bytes : 1;
            ++glyphIndex;
            continue;
        }
        if (i > begin) {
            const int beginGlyph =
                glyphIndex - static_cast<int>(characterCount(text.substr(begin, i - begin)));
            result.commands.push_back({DrawKind::Text, beginGlyph * cell, 0, glyphIndex * cell,
                                       size, size, text.substr(begin, i - begin)});
        }
        if (!end) {
            int smaller = std::max(8, size * 2 / 3);
            int x = glyphIndex * cell + (cell - smaller / 2) / 2;
            int y = (size - smaller) / 2;
            result.commands.push_back(
                {DrawKind::Text, x, y, x + smaller / 2, y + smaller, smaller, "*"});
        }
        if (end)
            break;
        begin = i + ch.bytes;
        ++i;
        ++glyphIndex;
    }
    return result;
}
void line(MathLayout &layout, int x, int y, int x2, int y2) {
    layout.commands.push_back({DrawKind::Line, x, y, x2, y2, 0, {}});
}
int limitAnnotationSize(int size) {
    // A 12px cell keeps all five bitmap ink columns. At 11px the odd-width
    // rasterizer has only three ink columns, making x/0 and arrows hard to read.
    return std::max(12, (size * 11 + 8) / 16);
}
MathLayout piSymbol(int size) {
    MathLayout result;
    result.width = 2 * (size / 2);
    result.height = size;
    result.baseline = size * 3 / 4;
    const int top = std::max(2, size / 4), bottom = size - 2;
    const int left = result.width / 3, right = result.width * 2 / 3;
    line(result, 1, top + 2, 3, top);
    line(result, 3, top, result.width - 2, top);
    line(result, left, top, left - 1, bottom);
    line(result, right, top, right - 1, bottom - 2);
    line(result, right - 1, bottom - 2, right, bottom);
    line(result, right, bottom, result.width - 2, bottom - 1);
    return result;
}
MathLayout rightArrow(int size) {
    MathLayout result;
    result.width = size + 2;
    result.height = size;
    result.baseline = size * 3 / 4;
    const int y = size / 2, x = result.width - 1, head = std::max(3, size / 4);
    line(result, 0, y, x, y);
    line(result, x - head, y - head, x, y);
    line(result, x - head, y + head, x, y);
    return result;
}
MathLayout integrationConstantSymbol(int size) {
    MathLayout result;
    result.width = std::max(8, size * 3 / 4);
    result.height = size;
    result.baseline = size * 3 / 4;
    // A calligraphic, slanted C. This is a display-only symbol, independent
    // of ASCII C and of the bitmap font used for ordinary variable names.
    auto curve = [&](double x0, double y0, double x1, double y1, double x2, double y2, double x3,
                     double y3) {
        int px = std::lround(x0 * (result.width - 1)), py = std::lround(y0 * (size - 1));
        for (int i = 1; i <= 16; ++i) {
            const double t = double(i) / 16, u = 1 - t;
            const int x = std::lround(
                (u * u * u * x0 + 3 * u * u * t * x1 + 3 * u * t * t * x2 + t * t * t * x3) *
                (result.width - 1));
            const int y = std::lround(
                (u * u * u * y0 + 3 * u * u * t * y1 + 3 * u * t * t * y2 + t * t * t * y3) *
                (size - 1));
            if (x != px || y != py)
                line(result, px, py, x, y);
            px = x;
            py = y;
        }
    };
    curve(.88, .28, .98, .01, .50, .02, .27, .32);
    curve(.27, .32, .00, .64, .05, .97, .40, .89);
    curve(.40, .89, .61, .85, .80, .71, .91, .55);
    curve(.88, .28, .82, .33, .75, .32, .70, .25);
    return result;
}
template <class... Parts> MathLayout join(Parts &&...layouts) {
    std::array<MathLayout, sizeof...(Parts)> parts{{std::forward<Parts>(layouts)...}};
    MathLayout result;
    int descent = 0;
    std::size_t commands = 0, stops = 0;
    for (const auto &part : parts) {
        result.baseline = std::max(result.baseline, part.baseline);
        descent = std::max(descent, part.height - part.baseline);
        commands += part.commands.size();
        stops += part.stops.size();
    }
    result.commands.reserve(commands);
    result.stops.reserve(stops);
    result.height = result.baseline + descent;
    for (auto &part : parts) {
        append(result, part, result.width, result.baseline - part.baseline);
        result.width += part.width;
    }
    return result;
}
MathLayout partialSymbol(int size) {
    MathLayout result;
    result.width = size / 2;
    result.height = size;
    result.baseline = size * 3 / 4;
    // Vector glyph: the bitmap font has no Unicode partial-derivative character.
    const double points[][2] = {{.1, .15},  {.4, .05},  {.8, .2},  {.85, .5}, {.65, .8},
                                {.25, .85}, {.05, .65}, {.2, .45}, {.55, .4}, {.8, .5}};
    for (std::size_t i = 1; i < 10; ++i)
        line(result, std::lround(points[i - 1][0] * result.width),
             std::lround(points[i - 1][1] * size), std::lround(points[i][0] * result.width),
             std::lround(points[i][1] * size));
    return result;
}
MathLayout cursiveY(int size) {
    MathLayout result;
    result.width = size / 2 + 1;
    result.height = size;
    result.baseline = size * 3 / 4;
    // Mathematical italic y: slanted upper bowl and a descending right stroke.
    // Coordinates are drawn directly, keeping small LCD sizes independent of fonts.
    auto curve = [&](double x0, double y0, double x1, double y1, double x2, double y2) {
        int px = std::lround(x0 * (result.width - 1)), py = std::lround(y0 * (size - 1));
        for (int i = 1; i <= 12; ++i) {
            const double t = double(i) / 12, u = 1 - t;
            const int x =
                std::lround((u * u * x0 + 2 * u * t * x1 + t * t * x2) * (result.width - 1));
            const int y = std::lround((u * u * y0 + 2 * u * t * y1 + t * t * y2) * (size - 1));
            if (x != px || y != py)
                line(result, px, py, x, y);
            px = x;
            py = y;
        }
    };
    curve(.02, .35, .23, .12, .30, .28);
    curve(.30, .28, .30, .77, .56, .61);
    curve(.56, .61, .73, .48, .86, .22);
    curve(.96, .22, .77, .70, .43, .91);
    curve(.43, .91, .06, 1.10, .08, .85);
    curve(.08, .85, .14, .79, .22, .88);
    return result;
}
MathLayout integralSymbol(int size, int height) {
    MathLayout result;
    result.width = size;
    result.height = height;
    result.baseline = height / 2 + size / 4;
    int oldX = 0, oldY = 0;
    for (int i = 0; i <= height; ++i) {
        double t = double(i) / height;
        int x = std::lround(size * (.5 + .3 * std::pow(1 - 2 * t, 3)));
        if (i)
            line(result, oldX, oldY, x, i);
        oldX = x;
        oldY = i;
    }
    line(result, oldX, height, oldX - size / 8, height - 2);
    line(result, size * 4 / 5, 0, size * 4 / 5 + size / 8, 2);
    return result;
}
MathLayout boundedIntegralSymbol(int size, int bodyHeight, MathLayout lower, MathLayout upper) {
    // Limits sit beside the ends of the glyph instead of adding two rows to
    // its height. Ordinary bounds then fit the Calc viewport at the full size.
    const int gap = std::max(4, size / 4);
    const int height = std::max({size * 2, bodyHeight, lower.height + upper.height + gap});
    auto symbol = integralSymbol(size, height);
    MathLayout result;
    result.width = symbol.width + 2 + std::max(lower.width, upper.width) + 3;
    result.height = height + 1;
    result.baseline = symbol.baseline;
    result.commands.reserve(symbol.commands.size() + lower.commands.size() + upper.commands.size());
    result.stops.reserve(lower.stops.size() + upper.stops.size());
    append(result, upper, symbol.width + 2, 0);
    append(result, lower, symbol.width + 2, height - lower.height);
    append(result, symbol, 0, 0);
    return result;
}
MathLayout sigmaSymbol(int size) {
    MathLayout result;
    result.width = std::max(12, size * 3 / 4);
    result.height = size * 2;
    result.baseline = size * 3 / 2;
    const int right = result.width - 2;
    line(result, 1, 1, right, 1);
    line(result, 1, 1, right, size);
    line(result, right, size, 1, result.height - 2);
    line(result, right, result.height - 2, 1, result.height - 2);
    return result;
}
} // namespace
void MathRenderer::setEngineeringImaginary(bool enabled) {
    if (engineeringImaginary_ == enabled)
        return;
    engineeringImaginary_ = enabled;
    cache_.clear();
    cacheBytes_ = 0;
    scratch_ = {};
    fittedKey_.clear();
}
void MathRenderer::setNamedMemoryNames(
    std::shared_ptr<const std::vector<std::string>> names) noexcept {
    if (namedMemoryNames_ == names ||
        (namedMemoryNames_ && names && *namedMemoryNames_ == *names) ||
        ((!namedMemoryNames_ || namedMemoryNames_->empty()) && (!names || names->empty())))
        return;
    namedMemoryNames_ = std::move(names);
    cache_.clear();
    cacheBytes_ = 0;
    scratch_ = {};
    previous_ = {};
    fittedKey_.clear();
}
void MathRenderer::setNamedMemoryNames(std::vector<std::string> names) {
    setNamedMemoryNames(std::make_shared<const std::vector<std::string>>(std::move(names)));
}
void MathRenderer::configureDepth(std::size_t maximum) {
    if (!maximum || maximum > 132)
        throw std::invalid_argument("Invalid layout depth limit");
    if (maxDepth_ == maximum)
        return;
    maxDepth_ = maximum;
    configureCache(maxEntries_, maxBytes_);
}
int MathRenderer::viewportFontSize(const MathBox &box, int maximum, int height) {
    if (maximum < 8 || maximum > 64)
        throw std::invalid_argument("Invalid math font size");
    std::string key = std::to_string(maximum) + ":" + std::to_string(height) + ":";
    const auto signatureOffset = key.size();
    signature(box, key, false, maxDepth_);
    if (key == fittedKey_)
        return fittedSize_;
    const int minimum = std::min(maximum, 12);
    int fitted = minimum;
    for (int size = maximum; size >= minimum; size -= 2) {
        std::string layoutKey = "R:";
        layoutKey += std::to_string(size);
        layoutKey += ':';
        layoutKey.append(key, signatureOffset, std::string::npos);
        const auto &layout = measureCached(box, size, false, std::move(layoutKey));
        if (layout.height <= height) {
            fitted = size;
            break;
        }
    }
    if (key.size() <= 4096) {
        fittedKey_ = std::move(key);
        fittedSize_ = fitted;
    }
    return fitted;
}
MathLayout MathRenderer::measure(const MathBox &box, int fontSize) {
    return measureCached(box, fontSize, true);
}
const MathLayout &MathRenderer::measureResult(const MathBox &box, int fontSize) {
    return measureCached(box, fontSize, false);
}
const MathLayout &MathRenderer::measureCached(const MathBox &box, int fontSize, bool editable) {
    if (fontSize < 8 || fontSize > 64)
        throw std::invalid_argument("Font size must be 8..64");
    std::string key = editable ? "E:" : "R:";
    key += std::to_string(fontSize);
    key += ':';
    signature(box, key, editable, maxDepth_);
    return measureCached(box, fontSize, editable, std::move(key));
}
const MathLayout &MathRenderer::measureCached(const MathBox &box, int fontSize, bool editable,
                                              std::string key) {
    auto found = std::find_if(cache_.begin(), cache_.end(),
                              [&](const CacheEntry &entry) { return entry.key == key; });
    if (found != cache_.end()) {
        ++hits_;
        cache_.splice(cache_.begin(), cache_, found);
        return cache_.front().layout;
    }
    ++builds_;
    auto result = build(box, fontSize, editable);
    if (engineeringImaginary_)
        for (auto &command : result.commands)
            if (command.kind == DrawKind::Text)
                for (std::size_t i = 0; i < command.text.size(); ++i)
                    if (command.text[i] == 'i' &&
                        (i == 0 ||
                         !std::isalnum(static_cast<unsigned char>(command.text[i - 1]))) &&
                        (i + 1 == command.text.size() ||
                         !std::isalnum(static_cast<unsigned char>(command.text[i + 1]))))
                        command.text[i] = 'j';
    // Retain only complete expressions, not duplicate display lists for every ancestor.
    std::size_t bytes = sizeof(CacheEntry) + key.capacity() + 64 +
                        result.commands.capacity() * sizeof(DrawCommand) +
                        result.stops.capacity() * sizeof(CursorStop);
    for (const auto &command : result.commands)
        bytes += command.text.capacity() + 1;
    if (maxEntries_ && bytes <= maxBytes_) {
        // Evict only the least recently used expression; preserve other useful entries.
        while (cache_.size() >= maxEntries_ || cacheBytes_ > maxBytes_ - bytes) {
            cacheBytes_ -= cache_.back().bytes;
            cache_.pop_back();
        }
        cache_.push_front({std::move(key), std::move(result), bytes});
        cacheBytes_ += bytes;
        scratch_ = {};
        return cache_.front().layout;
    }
    // Oversized expressions remain displayable without retaining extra cache copies.
    scratch_ = std::move(result);
    return scratch_;
}
MathLayout MathRenderer::build(const MathBox &box, int fontSize, bool editable) {
    if (box.kind == BoxKind::Text && (box.text == "pi" || box.text == "π"))
        return piSymbol(fontSize);
    // These are standalone mathematical symbols. Function labels and ordinary text
    // continue through textLayout unchanged.
    if (box.kind == BoxKind::Text && box.text == "y")
        return cursiveY(fontSize);
    if (box.kind == BoxKind::Text && box.text == "*") {
        MathLayout result;
        result.width = fontSize / 2;
        if (result.width % 2 == 0)
            ++result.width;
        result.height = fontSize;
        result.baseline = fontSize * 3 / 4;
        const int side = result.width - 3, top = (fontSize - side - 1) / 2;
        line(result, 1, top, 1 + side, top + side);
        line(result, 1, top + side, 1 + side, top);
        return result;
    }
    if (box.kind == BoxKind::Text && (box.text == "theta" || box.text == "θ")) {
        MathLayout result;
        result.width = fontSize * 2 / 3 + 2;
        result.height = fontSize;
        result.baseline = fontSize * 3 / 4;
        const double rx = std::max(2., (result.width - 3) / 2.), ry = (fontSize - 3) / 2.;
        int oldX = int(rx + 1 + rx), oldY = int(ry + 1);
        for (int i = 1; i <= 48; ++i) {
            double angle = i * 6.283185307179586 / 48;
            int x = std::lround(rx + 1 + rx * std::cos(angle)),
                y = std::lround(ry + 1 + ry * std::sin(angle));
            line(result, oldX, oldY, x, y);
            oldX = x;
            oldY = y;
        }
        line(result, 1, std::lround(ry + 1), result.width - 2, std::lround(ry + 1));
        return result;
    }
    if (box.kind == BoxKind::Text) {
        auto result = textLayout(box.text, fontSize);
        if (namedMemoryNames_ && language::isMemoryName(box.text, *namedMemoryNames_))
            applyRole(result, MathRole::MemoryName);
        else if (language::isFunctionName(box.text))
            applyRole(result, MathRole::FunctionName);
        return result;
    }
    struct Pending {
        const MathBox *box;
        int fontSize;
        std::size_t next = 0;
        std::vector<MathLayout> parts;
        std::vector<std::string> bound;
        Pending(const MathBox &value, int size, std::vector<std::string> names = {})
            : box(&value), fontSize(size), bound(std::move(names)) {
            parts.reserve(value.children.size());
        }
    };
    // Explicit postorder traversal keeps large composition frames off the recursive
    // UI task stack, including nested fractions/powers in long calculation results.
    std::vector<Pending> pending;
    pending.reserve(16);
    pending.emplace_back(box, fontSize);
    while (!pending.empty()) {
        auto &current = pending.back();
        const auto &node = *current.box;
        if (node.kind != BoxKind::Text && current.next < node.children.size()) {
            const auto index = current.next++;
            const bool integralLimit =
                (node.kind == BoxKind::DefiniteIntegral && index >= 2) ||
                (node.kind == BoxKind::Summation && index >= 1) ||
                (node.kind == BoxKind::DoubleIntegral && node.children.size() == 7 &&
                 (index == 2 || index == 3 || index >= 5));
            const bool small =
                (node.kind == BoxKind::Power && index == 1) || node.kind == BoxKind::Combination ||
                node.kind == BoxKind::Permutation ||
                ((node.kind == BoxKind::Derivative || node.kind == BoxKind::PartialDerivative) &&
                 index >= 2 && (node.text != "ndiff" || index == 3)) ||
                (node.kind == BoxKind::Derivative && index == 1 &&
                 notation_ == DerivativeNotation::Lagrange);
            const auto size = node.kind == BoxKind::Limit && index >= 1
                                  ? limitAnnotationSize(current.fontSize)
                              : integralLimit ? std::max(8, (current.fontSize * 11 + 8) / 16)
                              : small         ? std::max(8, current.fontSize * 3 / 4)
                                              : current.fontSize;
            const auto *child = node.children[index].get();
            auto bound = current.bound;
            for (int slot : binderSlots(node))
                if (slot >= 0 && std::size_t(slot) < node.children.size() &&
                    (index == 0 || index == std::size_t(slot) ||
                     (node.kind == BoxKind::DoubleIntegral && slot == 4 &&
                      (index == 2 || index == 3)))) {
                    auto name = selectorName(*node.children[slot]);
                    if (!name.empty())
                        bound.push_back(std::move(name));
                }
            pending.emplace_back(*child, size, std::move(bound));
            continue;
        }
        auto layout = node.kind == BoxKind::Text
                          ? ((node.text == "theta" || node.text == "θ" || node.text == "y" ||
                              node.text == "*" || node.text == "pi" || node.text == "π")
                                 ? build(node, current.fontSize, editable)
                                 : textLayout(node.text, current.fontSize))
                          : compose(node, current.fontSize, editable, std::move(current.parts),
                                    current.bound);
        if (node.kind == BoxKind::Text) {
            const auto canonicalName = language::canonicalGreekIdentifier(node.text);
            if (namedMemoryNames_ && language::isMemoryName(canonicalName, *namedMemoryNames_) &&
                std::find(current.bound.begin(), current.bound.end(), canonicalName) ==
                    current.bound.end())
                applyRole(layout, MathRole::MemoryName);
            else if (language::isFunctionName(node.text))
                applyRole(layout, MathRole::FunctionName);
        }
        pending.pop_back();
        if (pending.empty())
            return layout;
        pending.back().parts.push_back(std::move(layout));
    }
    return {};
}
MathLayout MathRenderer::compose(const MathBox &box, int fontSize, bool editable,
                                 std::vector<MathLayout> parts,
                                 const std::vector<std::string> &bound) {
    if (box.kind == BoxKind::IntegrationConstant) {
        if (!parts.empty())
            throw std::invalid_argument("An integration constant annotation has no slots");
        return integrationConstantSymbol(fontSize);
    }
    MathLayout result;
    {
        if (box.kind != BoxKind::Derivative && box.kind != BoxKind::PartialDerivative &&
            box.kind != BoxKind::Integral && box.kind != BoxKind::DefiniteIntegral &&
            box.kind != BoxKind::IntegralWithConstant && box.kind != BoxKind::Summation)
            reserveParts(result, parts, 5, editable ? parts.size() + 1 : 0);
        if (box.kind == BoxKind::Combination || box.kind == BoxKind::Permutation) {
            if (parts.size() != 2)
                throw std::invalid_argument("Combination/permutation requires two slots");
            auto symbol = textLayout(box.kind == BoxKind::Combination ? "C" : "P", fontSize);
            const int subY = std::max(0, symbol.baseline - parts[0].baseline + fontSize / 3);
            append(result, parts[0], 0, subY);
            append(result, symbol, parts[0].width + 2, 0);
            append(result, parts[1], parts[0].width + symbol.width + 4, subY);
            result.width = parts[0].width + symbol.width + parts[1].width + 4;
            result.height =
                std::max(symbol.height, subY + std::max(parts[0].height, parts[1].height));
            result.baseline = symbol.baseline;
        } else if (box.kind == BoxKind::Matrix) {
            const auto columns = std::stoul(box.text);
            if (!columns || columns > 8 || parts.empty() || parts.size() % columns ||
                parts.size() / columns > 8)
                throw std::invalid_argument("Invalid matrix layout shape");
            const auto rows = parts.size() / columns;
            std::array<int, 8> widths{}, baselines{}, descents{};
            for (std::size_t i = 0; i < parts.size(); ++i) {
                widths[i % columns] = std::max(widths[i % columns], parts[i].width);
                baselines[i / columns] = std::max(baselines[i / columns], parts[i].baseline);
                descents[i / columns] =
                    std::max(descents[i / columns], parts[i].height - parts[i].baseline);
            }
            result.width = 12;
            for (std::size_t column = 0; column < columns; ++column)
                result.width += widths[column] + (column + 1 < columns ? fontSize / 2 : 0);
            int y = 2;
            for (std::size_t row = 0; row < rows; ++row) {
                int x = 6;
                for (std::size_t column = 0; column < columns; ++column) {
                    auto &part = parts[row * columns + column];
                    append(result, part, x + (widths[column] - part.width) / 2,
                           y + baselines[row] - part.baseline);
                    x += widths[column] + fontSize / 2;
                }
                y += baselines[row] + descents[row] + (row + 1 < rows ? 4 : 0);
            }
            result.height = y + 2;
            result.baseline = result.height / 2 + fontSize / 4;
            for (int x : {0, result.width - 1}) {
                const int inner = x == 0 ? 4 : x - 4;
                line(result, x, 0, x, result.height - 1);
                line(result, x, 0, inner, 0);
                line(result, x, result.height - 1, inner, result.height - 1);
            }
        } else if (box.kind == BoxKind::Derivative || box.kind == BoxKind::PartialDerivative) {
            const bool numeric = box.text == "ndiff";
            if ((!numeric && parts.size() != 2 && parts.size() != 3) ||
                (numeric && parts.size() != 3 && parts.size() != 4))
                throw std::invalid_argument(
                    "Derivative requires expression, variable and optional order/point");
            const bool ordered = parts.size() == (numeric ? 4u : 3u);
            auto variable = parts[1];
            auto order = ordered ? parts[numeric ? 3 : 2] : MathLayout{};
            auto raised = [](MathLayout base, MathLayout exponent) {
                MathLayout out;
                int shift = exponent.height * 2 / 3;
                out.width = base.width + exponent.width + 1;
                out.height = std::max(base.height + shift, exponent.height);
                out.baseline = shift + base.baseline;
                append(out, base, 0, shift);
                append(out, exponent, base.width + 1, 0);
                return out;
            };
            auto expression =
                join(textLayout("(", fontSize), std::move(parts[0]), textLayout(")", fontSize));
            bool partial =
                box.kind == BoxKind::PartialDerivative || notation_ == DerivativeNotation::Partial;
            if (!partial && notation_ == DerivativeNotation::Lagrange) {
                if (ordered)
                    result = raised(std::move(expression),
                                    join(textLayout("(", std::max(8, fontSize * 3 / 4)),
                                         std::move(order),
                                         textLayout(")", std::max(8, fontSize * 3 / 4))));
                else
                    result = join(std::move(expression), textLayout("'", fontSize));
                append(result, parts[1], result.width, result.baseline + 2);
                result.width += parts[1].width;
                result.height = std::max(result.height, result.baseline + 2 + parts[1].height);
            } else {
                auto symbol = partial ? partialSymbol(fontSize) : textLayout("d", fontSize);
                auto denominator = join(symbol, ordered ? raised(std::move(parts[1]), order)
                                                        : std::move(parts[1]));
                if (ordered)
                    symbol = raised(std::move(symbol), std::move(order));
                MathLayout operation;
                operation.width = std::max(symbol.width, denominator.width) + 8;
                operation.height = symbol.height + denominator.height + 7;
                operation.baseline = symbol.height + 4 + fontSize / 4;
                append(operation, symbol, (operation.width - symbol.width) / 2, 0);
                append(operation, denominator, (operation.width - denominator.width) / 2,
                       symbol.height + 7);
                line(operation, 1, symbol.height + 3, operation.width - 2, symbol.height + 3);
                result = join(std::move(operation), std::move(expression));
            }
            if (numeric)
                result = join(std::move(result), textLayout(" |", fontSize), std::move(variable),
                              textLayout("=", fontSize), std::move(parts[2]));
        } else if (box.kind == BoxKind::DoubleIntegral) {
            const bool bounded = parts.size() == 7;
            if (!bounded && parts.size() != 3)
                throw std::invalid_argument("Double integral slots");
            auto makeSymbol = [&](int lower, int upper) {
                if (bounded)
                    return boundedIntegralSymbol(fontSize, parts[0].height, std::move(parts[lower]),
                                                 std::move(parts[upper]));
                return integralSymbol(fontSize, std::max(fontSize * 2, parts[0].height));
            };
            auto outer = makeSymbol(5, 6), inner = makeSymbol(2, 3);
            result = join(std::move(outer), std::move(inner), std::move(parts[0]),
                          textLayout(" d", fontSize), std::move(parts[1]),
                          textLayout(" d", fontSize), std::move(parts[bounded ? 4 : 2]));
        } else if (box.kind == BoxKind::Integral || box.kind == BoxKind::DefiniteIntegral ||
                   box.kind == BoxKind::IntegralWithConstant) {
            bool definite = box.kind == BoxKind::DefiniteIntegral;
            bool constant = box.kind == BoxKind::IntegralWithConstant;
            if (parts.size() != (definite ? 4u : constant ? 3u : 2u))
                throw std::invalid_argument(
                    "Integral requires expression, variable and optional bounds");
            auto symbol = definite
                              ? boundedIntegralSymbol(fontSize, parts[0].height,
                                                      std::move(parts[2]), std::move(parts[3]))
                              : integralSymbol(fontSize, std::max(fontSize * 2, parts[0].height));
            result = join(std::move(symbol), std::move(parts[0]), textLayout(" d", fontSize),
                          std::move(parts[1]));
            if (constant)
                result = join(std::move(result), textLayout(" + ", fontSize), std::move(parts[2]));
        } else if (box.kind == BoxKind::Summation) {
            if (parts.size() != 4)
                throw std::invalid_argument("Summation requires four slots");
            auto symbol = sigmaSymbol(fontSize);
            auto lower = join(std::move(parts[1]), textLayout("=", std::max(8, fontSize * 11 / 16)),
                              std::move(parts[2]));
            const int limitWidth = std::max({symbol.width, lower.width, parts[3].width});
            result.width = limitWidth + 4 + parts[0].width;
            const int gap = std::max(2, fontSize / 8);
            const int symbolY = parts[3].height + gap;
            result.baseline = symbolY + symbol.baseline;
            if (parts[0].baseline > result.baseline)
                result.baseline = parts[0].baseline;
            const int topShift = result.baseline - (symbolY + symbol.baseline);
            const int lowerY = symbolY + symbol.height + gap;
            result.height = std::max(lowerY + lower.height + topShift,
                                     result.baseline + parts[0].height - parts[0].baseline);
            append(result, symbol, (limitWidth - symbol.width) / 2, symbolY + topShift);
            append(result, parts[0], limitWidth + 4, result.baseline - parts[0].baseline);
            append(result, parts[3], (limitWidth - parts[3].width) / 2, topShift);
            append(result, lower, (limitWidth - lower.width) / 2, lowerY + topShift);
        } else if (box.kind == BoxKind::Limit) {
            if (parts.size() != 3 && parts.size() != 4)
                throw std::invalid_argument("Limit requires three or four slots");
            const int baseSize = limitAnnotationSize(fontSize);
            const bool directional = parts.size() == 4;
            auto annotation =
                join(std::move(parts[1]), textLayout(" ", baseSize), rightArrow(baseSize),
                     textLayout(" ", baseSize), std::move(parts[2]));
            if (directional && !box.children[3]->children.empty()) {
                std::string enteredDirection;
                bool textOnly = true;
                for (const auto &part : box.children[3]->children) {
                    if (part->kind != BoxKind::Text) {
                        textOnly = false;
                        break;
                    }
                    enteredDirection += part->text;
                }
                if (textOnly && (enteredDirection == "1" || enteredDirection == "-1")) {
                    auto stops = std::move(parts[3].stops);
                    parts[3] = textLayout(enteredDirection == "1" ? "+" : "-", baseSize);
                    parts[3].stops = std::move(stops);
                }
            }
            auto label = textLayout("lim", fontSize);
            const int directionWidth = directional ? parts[3].width + 2 : 0;
            const int bodyX = std::max(label.width, annotation.width + directionWidth) + 5;
            result.width = bodyX + parts[0].width;
            const int labelY = std::max(0, parts[0].baseline - label.baseline);
            const int annotationY = labelY + label.height + 2;
            result.baseline = labelY + label.baseline;
            const int bodyY = result.baseline - parts[0].baseline;
            result.height = std::max(annotationY + annotation.height, bodyY + parts[0].height);
            append(result, label, 0, labelY);
            append(result, annotation, 0, annotationY);
            append(result, parts[0], bodyX, result.baseline - parts[0].baseline);
            if (directional) {
                auto &direction = parts[3];
                const int dx = annotation.width + 1;
                const int dy = std::max(0, annotationY - direction.height / 2);
                append(result, direction, dx, dy);
                result.width = std::max(result.width, dx + direction.width);
            }
        } else if (box.kind == BoxKind::Fraction || box.kind == BoxKind::Power) {
            if (parts.size() != 2)
                throw std::invalid_argument("Two slots required");
            auto &a = parts[0];
            auto &b = parts[1];
            if (box.kind == BoxKind::Fraction) {
                result.width = std::max(a.width, b.width) + 8;
                result.height = a.height + b.height + 7;
                result.baseline = a.height + 4 + fontSize / 4;
                append(result, a, (result.width - a.width) / 2, 0);
                append(result, b, (result.width - b.width) / 2, a.height + 7);
                line(result, 1, a.height + 3, result.width - 2, a.height + 3);
            } else {
                int shift = b.height * 2 / 3;
                result.width = a.width + b.width + 2;
                result.height = std::max(a.height + shift, b.height);
                result.baseline = shift + a.baseline;
                append(result, a, 0, shift);
                append(result, b, a.width + 2, 0);
            }
        } else if (box.kind == BoxKind::Root) {
            if (parts.size() != 1)
                throw std::invalid_argument("Root slot required");
            auto &a = parts[0];
            result.width = a.width + 12;
            result.height = a.height + 4;
            result.baseline = a.baseline + 4;
            append(result, a, 12, 4);
            line(result, 0, result.height / 2, 3, result.height / 2 - 2);
            line(result, 3, result.height / 2 - 2, 6, result.height - 2);
            line(result, 6, result.height - 2, 10, 1);
            line(result, 10, 1, result.width - 1, 1);
        } else {
            bool grouped = box.kind == BoxKind::Parentheses || box.kind == BoxKind::Function ||
                           box.kind == BoxKind::Array;
            MathLayout prefix;
            if (grouped) {
                if (box.kind == BoxKind::Function &&
                    (box.text == "asin" || box.text == "acos" || box.text == "atan")) {
                    auto base = textLayout(box.text.substr(1), fontSize),
                         exponent = textLayout("-1", std::max(8, fontSize * 3 / 4));
                    int shift = exponent.height * 2 / 3;
                    MathLayout raised;
                    raised.width = base.width + exponent.width + 1;
                    raised.height = base.height + shift;
                    raised.baseline = base.baseline + shift;
                    append(raised, base, 0, shift);
                    append(raised, exponent, base.width + 1, 0);
                    prefix = join(std::move(raised), textLayout("(", fontSize));
                } else
                    prefix = textLayout((box.kind == BoxKind::Function ? box.text : "") +
                                            (box.kind == BoxKind::Array ? "[" : "("),
                                        fontSize);
            }
            if (box.kind == BoxKind::Function && language::isFunctionName(box.text)) {
                applyRole(prefix, MathRole::FunctionName);
                for (auto &command : prefix.commands)
                    if (command.kind == DrawKind::Text && command.text == "(")
                        command.role = MathRole::Normal;
            }
            result.baseline = std::max(fontSize * 3 / 4, prefix.baseline);
            int descent = std::max(fontSize - fontSize * 3 / 4, prefix.height - prefix.baseline);
            for (const auto &part : parts) {
                result.baseline = std::max(result.baseline, part.baseline);
                descent = std::max(descent, part.height - part.baseline);
            }
            result.height = result.baseline + descent;
            int x = 0;
            if (grouped) {
                append(result, prefix, 0, result.baseline - prefix.baseline);
                x = prefix.width;
            }
            if (parts.empty() && !grouped) {
                result.commands.push_back(
                    {DrawKind::Placeholder, 2, 2, fontSize / 2, fontSize - 2, 0, {}});
                if (editable)
                    result.stops.push_back({box.id, 0, {0, 0, fontSize / 2 + 4, result.height}});
                x = fontSize / 2 + 4;
            }
            if (box.kind == BoxKind::Row) {
                // Classify complete identifiers before painting. Never skip a glyph or
                // cursor stop while scanning a multi-character identifier.
                for (std::size_t i = 0; i < parts.size(); ++i)
                    if (box.children[i]->kind == BoxKind::Text)
                        applyRole(parts[i], MathRole::Normal);
                std::size_t first = 0;
                while (first < parts.size()) {
                    const auto &child = *box.children[first];
                    const bool starts = child.kind == BoxKind::Text && !child.text.empty() &&
                                        (language::containsGreek(child.text) ||
                                         std::isalpha(static_cast<unsigned char>(child.text[0])) ||
                                         child.text[0] == '_');
                    if (!starts || !identifierFragment(child.text)) {
                        ++first;
                        continue;
                    }
                    std::string identifier;
                    auto end = first;
                    while (end < parts.size() && box.children[end]->kind == BoxKind::Text &&
                           identifierFragment(box.children[end]->text))
                        identifier += box.children[end++]->text;
                    const bool exponent =
                        identifier == "E" && first > 0 &&
                        box.children[first - 1]->kind == BoxKind::Text &&
                        !box.children[first - 1]->text.empty() &&
                        std::isdigit(
                            static_cast<unsigned char>(box.children[first - 1]->text.back())) &&
                        end + 1 < parts.size() && box.children[end]->kind == BoxKind::Text &&
                        (box.children[end]->text == "+" || box.children[end]->text == "-") &&
                        box.children[end + 1]->kind == BoxKind::Text &&
                        !box.children[end + 1]->text.empty() &&
                        std::isdigit(
                            static_cast<unsigned char>(box.children[end + 1]->text.front()));
                    const bool registered =
                        !exponent && namedMemoryNames_ &&
                        std::find(namedMemoryNames_->begin(), namedMemoryNames_->end(),
                                  language::canonicalGreekIdentifier(identifier)) !=
                            namedMemoryNames_->end() &&
                        std::find(bound.begin(), bound.end(),
                                  language::canonicalGreekIdentifier(identifier)) == bound.end();
                    const bool function = language::isFunctionName(identifier);
                    // Standalone y is mathematical italic; inside a function or
                    // memory name it belongs to the ordinary identifier font.
                    if (characterCount(identifier) > 1)
                        for (auto token = first; token < end; ++token)
                            parts[token] = textLayout(box.children[token]->text, fontSize);
                    if (identifier == "pi" || identifier == "theta") {
                        // Typed letters retain cursor positions while complete
                        // legacy identifiers use their mathematical glyphs.
                        MathBox symbol(BoxKind::Text, identifier);
                        auto glyph = build(symbol, fontSize, editable);
                        if (identifier == "theta") {
                            const auto count = int(end - first);
                            for (auto token = first; token < end; ++token) {
                                const auto index = int(token - first);
                                parts[token].width =
                                    glyph.width * (index + 1) / count - glyph.width * index / count;
                            }
                        }
                        parts[first].commands = std::move(glyph.commands);
                        for (auto token = first + 1; token < end; ++token)
                            parts[token].commands.clear();
                    }
                    if (registered || function)
                        for (auto token = first; token < end; ++token)
                            applyRole(parts[token],
                                      registered ? MathRole::MemoryName : MathRole::FunctionName);
                    first = end;
                }
            }
            for (std::size_t i = 0; i < parts.size(); ++i) {
                if (editable && box.kind == BoxKind::Row)
                    result.stops.push_back({box.id, i, {x - 2, 0, 5, result.height}});
                append(result, parts[i], x, result.baseline - parts[i].baseline);
                x += parts[i].width;
                if ((box.kind == BoxKind::Function || box.kind == BoxKind::Array) &&
                    i + 1 < parts.size()) {
                    auto comma = textLayout(",", fontSize);
                    append(result, comma, x, result.baseline - comma.baseline);
                    x += comma.width;
                }
            }
            if (editable && box.kind == BoxKind::Row && !parts.empty())
                result.stops.push_back({box.id, parts.size(), {x - 2, 0, 5, result.height}});
            if (grouped) {
                auto close = textLayout(box.kind == BoxKind::Array ? "]" : ")", fontSize);
                append(result, close, x, result.baseline - close.baseline);
                x += close.width;
            }
            result.width = x;
        }
    }
    return result;
}
Frame MathRenderer::update(const MathBox &box, int fontSize, std::uint64_t cursorRow,
                           std::size_t cursorOffset, bool cursorVisible) {
    Frame frame;
    frame.layout = measure(box, fontSize);
    for (const auto &stop : frame.layout.stops)
        if (stop.row == cursorRow && stop.offset == cursorOffset) {
            auto &commands = frame.layout.commands;
            const auto placeholder =
                std::find_if(commands.begin(), commands.end(), [&](const DrawCommand &command) {
                    return command.kind == DrawKind::Placeholder &&
                           stop.bounds.contains(command.x, command.y) &&
                           stop.bounds.contains(command.x2, command.y2);
                });
            if (placeholder != commands.end()) {
                if (!cursorVisible)
                    commands.erase(placeholder);
            } else if (cursorVisible)
                line(frame.layout, stop.bounds.x + 2, stop.bounds.y, stop.bounds.x + 2,
                     stop.bounds.y + stop.bounds.height - 1);
            break;
        }
    int left = std::numeric_limits<int>::max(), top = left, right = 0, bottom = 0;
    auto include = [&](const DrawCommand &cmd) {
        left = std::min(left, std::min(cmd.x, cmd.x2));
        top = std::min(top, std::min(cmd.y, cmd.y2));
        right = std::max(right, std::max(cmd.x, cmd.x2) + 1);
        bottom = std::max(bottom, std::max(cmd.y, cmd.y2) + 1);
    };
    const auto &old = previous_.commands;
    const auto &now = frame.layout.commands;
    for (std::size_t i = 0; i < std::max(old.size(), now.size()); ++i)
        if (i >= old.size() || i >= now.size() || !(old[i] == now[i])) {
            if (i < old.size())
                include(old[i]);
            if (i < now.size())
                include(now[i]);
        }
    if (left != std::numeric_limits<int>::max())
        frame.dirty = Rect{left, top, right - left, bottom - top};
    previous_ = frame.layout;
    return frame;
}
std::optional<CursorStop> MathRenderer::hitTest(int x, int y) const {
    std::optional<CursorStop> best;
    double distance = std::numeric_limits<double>::infinity();
    for (const auto &stop : previous_.stops) {
        if (y < stop.bounds.y || y >= stop.bounds.y + stop.bounds.height)
            continue;
        double d = std::abs(x - (stop.bounds.x + 2));
        // Prefer the smaller, nested slot when distances coincide.
        if (d < distance || (d == distance && best && stop.bounds.height < best->bounds.height)) {
            best = stop;
            distance = d;
        }
    }
    return best;
}
} // namespace dentaku::ui
