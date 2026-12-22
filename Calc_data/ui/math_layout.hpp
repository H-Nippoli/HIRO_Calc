#pragma once
#include "math_editor.hpp"
#include <list>
#include <optional>

namespace dentaku::ui {
struct Rect {
    int x = 0, y = 0, width = 0, height = 0;
    bool contains(int px, int py) const;
};
enum class DrawKind { Text, Line, Placeholder };
enum class MathRole { Normal, FunctionName, MemoryName };
struct DrawCommand {
    DrawKind kind;
    int x, y, x2, y2, fontSize;
    std::string text;
    MathRole role = MathRole::Normal;
    bool operator==(const DrawCommand &other) const;
};
struct CursorStop {
    std::uint64_t row;
    std::size_t offset;
    Rect bounds;
};
struct MathLayout {
    int width = 0, height = 0, baseline = 0;
    std::vector<DrawCommand> commands;
    std::vector<CursorStop> stops;
};
struct Frame {
    MathLayout layout;
    std::optional<Rect> dirty;
};
// Device-independent display list. The LCD backend clips and redraws dirty regions.
// Text backend must use the fixed cell metrics: width=fontSize/2, height=fontSize.
enum class DerivativeNotation { Lagrange, Leibniz, Partial };
class MathRenderer {
  public:
    explicit MathRenderer(std::size_t entries = 256, std::size_t bytes = 1024 * 1024)
        : maxEntries_(entries), maxBytes_(bytes) {}
    void setDerivativeNotation(DerivativeNotation notation) {
        if (notation_ == notation)
            return;
        notation_ = notation;
        cache_.clear();
        cacheBytes_ = 0;
        scratch_ = {};
        fittedKey_.clear();
    }
    std::size_t cacheBytes() const {
        return cacheBytes_;
    }
    void configureCache(std::size_t entries, std::size_t bytes) {
        cache_.clear();
        cacheBytes_ = 0;
        scratch_ = {};
        previous_ = {};
        std::string().swap(fittedKey_);
        maxEntries_ = entries;
        maxBytes_ = bytes;
    }
    void configureDepth(std::size_t maximum);
    void setEngineeringImaginary(bool enabled);
    void setNamedMemoryNames(std::shared_ptr<const std::vector<std::string>> names) noexcept;
    void setNamedMemoryNames(std::vector<std::string> names);
    // Keep wide expressions readable and scroll horizontally. Only fit height;
    // if even 12px is too tall, retain it and allow vertical scrolling as well.
    int viewportFontSize(const MathBox &box, int maximum, int height);
    MathLayout measure(const MathBox &box, int fontSize = 16);
    // Read-only result: no edit stops, no layout copy, and reuse survives new box IDs.
    // The reference is valid until the next renderer call or notation change.
    const MathLayout &measureResult(const MathBox &box, int fontSize = 16);
    Frame update(const MathBox &box, int fontSize = 16, std::uint64_t cursorRow = 0,
                 std::size_t cursorOffset = 0, bool cursorVisible = true);
    std::optional<CursorStop> hitTest(int x, int y) const;
    std::size_t cacheHits() const {
        return hits_;
    }
    std::size_t layoutBuilds() const {
        return builds_;
    }

  private:
    DerivativeNotation notation_ = DerivativeNotation::Lagrange;
    bool engineeringImaginary_ = false;
    std::shared_ptr<const std::vector<std::string>> namedMemoryNames_;
    std::string fittedKey_;
    int fittedSize_ = 8;
    std::size_t maxDepth_ = 64;
    struct CacheEntry {
        std::string key;
        MathLayout layout;
        std::size_t bytes;
    };
    std::list<CacheEntry> cache_;
    MathLayout scratch_;
    MathLayout previous_;
    std::size_t hits_ = 0, builds_ = 0;
    std::size_t maxEntries_, maxBytes_, cacheBytes_ = 0;
    const MathLayout &measureCached(const MathBox &box, int fontSize, bool editable);
    const MathLayout &measureCached(const MathBox &box, int fontSize, bool editable,
                                    std::string key);
    MathLayout build(const MathBox &box, int fontSize, bool editable);
    MathLayout compose(const MathBox &box, int fontSize, bool editable,
                       std::vector<MathLayout> parts, const std::vector<std::string> &bound);
};
} // namespace dentaku::ui
