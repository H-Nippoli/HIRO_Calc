#pragma once
#include "core/ast.hpp"
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace dentaku::ui {
enum class BoxKind {
    Row,
    Text,
    Fraction,
    Power,
    Root,
    Parentheses,
    Function,
    Derivative,
    PartialDerivative,
    Integral,
    DefiniteIntegral,
    Array,
    Matrix,
    IntegralWithConstant,
    DoubleIntegral,
    Combination,
    Permutation,
    Summation,
    Limit,
    IntegrationConstant
};
struct MathBox {
    explicit MathBox(BoxKind kind = BoxKind::Row, std::string text = {});
    BoxKind kind;
    std::string text;
    std::uint64_t id;
    std::vector<std::unique_ptr<MathBox>> children;
};
std::unique_ptr<MathBox> boxFromAst(const AstNode &node, bool compactGroups = false,
                                    const std::vector<std::string> &knownNames = {});
// Decorate a displayed primitive without creating a user variable named C.
std::unique_ptr<MathBox> boxFromResult(const AstNode &node, bool arbitraryConstant = false);
std::unique_ptr<AstNode> astFromBox(const MathBox &box, bool preserveIdentifiers = false,
                                    const std::vector<std::string> &knownNames = {});

enum class Key {
    Left,
    Right,
    Up,
    Down,
    Backspace,
    Clear,
    Fraction,
    Power,
    Root,
    Parentheses,
    Derivative,
    PartialDerivative,
    Integral,
    DefiniteIntegral,
    ScientificNotation,
    Square
};
// Cursor always points at a gap in a Row. Empty rows are visible placeholders.
class MathEditor {
  public:
    MathEditor();
    const MathBox &root() const {
        return *root_;
    }
    std::uint64_t cursorRow() const {
        return row_->id;
    }
    std::size_t cursorOffset() const {
        return offset_;
    }
    void insert(const std::string &text);
    void insertLiteral(const std::string &text);
    bool insertFunction(const std::string &name, std::size_t slots = 0);
    void load(const AstNode &ast, bool characterStops = false);
    // Drafts may contain empty slots; keep them editable without requiring a valid AST.
    std::string sourceText() const;
    MathEditor(const MathEditor &other);
    MathEditor &operator=(const MathEditor &other);
    MathEditor(MathEditor &&) = default;
    MathEditor &operator=(MathEditor &&) = default;
    void key(Key key);
    bool select(std::uint64_t rowId, std::size_t offset);
    std::unique_ptr<AstNode> expression() const;
    void configure(std::size_t boxes, bool identifiers = false) {
        maxBoxes_ = boxes;
        preserveIdentifiers_ = identifiers;
    }
    void setNamedMemoryNames(std::shared_ptr<const std::vector<std::string>> names) noexcept {
        namedMemoryNames_ = std::move(names);
    }
    void setNamedMemoryNames(std::vector<std::string> names) {
        setNamedMemoryNames(std::make_shared<const std::vector<std::string>>(std::move(names)));
    }
    const std::vector<std::string> &namedMemoryNames() const noexcept {
        static const std::vector<std::string> empty;
        return namedMemoryNames_ ? *namedMemoryNames_ : empty;
    }

  private:
    std::unique_ptr<MathBox> root_;
    MathBox *row_;
    std::size_t offset_ = 0;
    std::size_t maxBoxes_ = 512;
    bool preserveIdentifiers_ = false;
    std::shared_ptr<const std::vector<std::string>> namedMemoryNames_;
    void structure(BoxKind kind, std::size_t slots);
    void horizontal(bool right);
    void vertical(bool down);
    void squarePrevious();
    void scientificNotation();
};
} // namespace dentaku::ui
