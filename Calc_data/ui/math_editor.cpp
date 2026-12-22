#include "math_editor.hpp"
#include "core/parser.hpp"
#include "core/tokenizer.hpp"
#include "core/command/command_catalog.hpp"
#include "core/identifier_names.hpp"
#include "core/greek_letters.hpp"
#include <algorithm>
#include <atomic>
#include <stdexcept>

namespace dentaku::ui {
namespace {
std::atomic<std::uint64_t> nextId{1};
std::unique_ptr<MathBox> rowOf(std::unique_ptr<MathBox> child) {
    auto row = std::make_unique<MathBox>();
    row->children.push_back(std::move(child));
    return row;
}
MathBox *parentOf(MathBox &root, const MathBox *child) {
    for (auto &item : root.children) {
        if (item.get() == child)
            return &root;
        if (auto *found = parentOf(*item, child))
            return found;
    }
    return nullptr;
}
MathBox *findRow(MathBox &root, std::uint64_t id) {
    if (root.id == id && root.kind == BoxKind::Row)
        return &root;
    for (auto &child : root.children)
        if (auto *found = findRow(*child, id))
            return found;
    return nullptr;
}
std::size_t countBoxes(const MathBox &box) {
    std::size_t count = 1;
    for (const auto &child : box.children)
        count += countBoxes(*child);
    return count;
}
std::size_t indexOf(const MathBox &parent, const MathBox *child) {
    for (std::size_t i = 0; i < parent.children.size(); ++i)
        if (parent.children[i].get() == child)
            return i;
    throw std::logic_error("Detached editor cursor");
}
std::unique_ptr<AstNode> parseRow(const MathBox &box, bool preserveIdentifiers,
                                  const std::vector<std::string> &knownNames) {
    if (box.children.empty())
        throw std::runtime_error("Incomplete expression: empty slot");
    std::string pendingText;
    std::vector<Token> tokens;
    std::vector<std::unique_ptr<AstNode>> structures;
    const auto flushText = [&]() {
        if (pendingText.empty())
            return;
        auto chunk = tokenize(pendingText, preserveIdentifiers, knownNames);
        chunk.pop_back();
        tokens.insert(tokens.end(), chunk.begin(), chunk.end());
        pendingText.clear();
    };
    for (const auto &child : box.children) {
        if (child->kind == BoxKind::Text)
            pendingText += child->text;
        else {
            flushText();
            // Insert a synthetic token directly: the normal tokenizer splits long variable names.
            if (!tokens.empty() && tokens.back().type == TokenType::Identifier &&
                (tokens.back().text.size() == 1 || tokens.back().text == "pi" ||
                 tokens.back().text == "theta" || language::containsGreek(tokens.back().text) ||
                 language::isMemoryName(tokens.back().text, knownNames)))
                tokens.push_back({TokenType::Operator, "*", 0});
            tokens.push_back({TokenType::LeftParen, "(", 0});
            tokens.push_back(
                {TokenType::Identifier, "$slot" + std::to_string(structures.size()), 0});
            tokens.push_back({TokenType::RightParen, ")", 0});
            structures.push_back(astFromBox(*child, preserveIdentifiers, knownNames));
        }
    }
    flushText();
    tokens.push_back({TokenType::End, "", 0});
    std::vector<Token> expanded;
    for (const auto &token : tokens) {
        if (!expanded.empty()) {
            const auto &prev = expanded.back();
            bool end = prev.type == TokenType::Number || prev.type == TokenType::Identifier ||
                       prev.type == TokenType::RightParen || prev.type == TokenType::RightBracket;
            bool begin = token.type == TokenType::Number || token.type == TokenType::Identifier ||
                         token.type == TokenType::LeftParen || token.type == TokenType::LeftBracket;
            bool call = prev.type == TokenType::Identifier && token.type == TokenType::LeftParen &&
                        prev.text != "pi" && prev.text != "theta" &&
                        !language::containsGreek(prev.text) &&
                        !language::isMemoryName(prev.text, knownNames);
            if (end && begin && !call)
                expanded.push_back({TokenType::Operator, "*", token.position});
        }
        expanded.push_back(token);
    }
    auto result = Parser(expanded, preserveIdentifiers ? 16 : 128).parse();
    // Resolve structured slots directly to ASTs; never serialize them through LaTeX or text.
    const auto resolve = [&](auto &&self, std::unique_ptr<AstNode> &node) -> void {
        if (node->type == NodeType::Variable) {
            for (std::size_t i = 0; i < structures.size(); ++i)
                if (node->text == "$slot" + std::to_string(i)) {
                    if (!structures[i])
                        throw std::invalid_argument("Reserved editor identifier");
                    node = std::move(structures[i]);
                    return;
                }
        }
        if (node->left)
            self(self, node->left);
        if (node->right)
            self(self, node->right);
        for (auto &argument : node->arguments)
            self(self, argument);
    };
    resolve(resolve, result);
    return result;
}
} // namespace
MathBox::MathBox(BoxKind kind, std::string text)
    : kind(kind), text(std::move(text)), id(nextId.fetch_add(1)) {}

std::unique_ptr<MathBox> boxFromAst(const AstNode &node, bool compactGroups,
                                    const std::vector<std::string> &knownNames) {
    if (node.type == NodeType::FunctionCall && node.text == "complex" &&
        node.arguments.size() == 2 && node.arguments[0]->type == NodeType::Number &&
        node.arguments[1]->type == NodeType::Number)
        return boxFromAst(*Parser(tokenize(astToString(node), false, knownNames)).parse(),
                          compactGroups, knownNames);
    if (node.type == NodeType::Number && node.numberValue.isExact() &&
        !node.numberValue.rational().isInteger()) {
        auto fraction = std::make_unique<MathBox>(BoxKind::Fraction);
        fraction->children.push_back(rowOf(std::make_unique<MathBox>(
            BoxKind::Text, std::to_string(node.numberValue.rational().numerator()))));
        fraction->children.push_back(rowOf(std::make_unique<MathBox>(
            BoxKind::Text, std::to_string(node.numberValue.rational().denominator()))));
        return fraction;
    }
    if (node.type == NodeType::Number || node.type == NodeType::Variable)
        return std::make_unique<MathBox>(BoxKind::Text, astToString(node));
    auto result = std::make_unique<MathBox>();
    if (node.type == NodeType::BinaryOperation && (node.text == "/" || node.text == "^")) {
        result->kind = node.text == "/" ? BoxKind::Fraction : BoxKind::Power;
        result->children.push_back(rowOf(boxFromAst(*node.left, compactGroups, knownNames)));
        result->children.push_back(rowOf(boxFromAst(*node.right, compactGroups, knownNames)));
    } else if (node.type == NodeType::FunctionCall) {
        result->kind =
            node.text == "sqrt" && node.arguments.size() == 1 ? BoxKind::Root : BoxKind::Function;
        if (node.arguments.size() == 2 &&
            (node.text == "ncr" || node.text == "nCr" || node.text == "nCn"))
            result->kind = BoxKind::Combination;
        if (node.arguments.size() == 2 &&
            (node.text == "npr" || node.text == "nPr" || node.text == "nPn"))
            result->kind = BoxKind::Permutation;
        if ((node.text == "diff" || node.text == "partial") &&
            (node.arguments.size() == 2 || node.arguments.size() == 3))
            result->kind =
                node.text == "partial" ? BoxKind::PartialDerivative : BoxKind::Derivative;
        else if (node.text == "ndiff" && (node.arguments.size() == 3 || node.arguments.size() == 4))
            result->kind = BoxKind::Derivative;
        else if (node.text == "doubleintegrate" &&
                 (node.arguments.size() == 3 || node.arguments.size() == 7))
            result->kind = BoxKind::DoubleIntegral;
        else if (node.text == "integrate" && node.arguments.size() == 3)
            result->kind = BoxKind::IntegralWithConstant;
        else if ((node.text == "sum" || node.text == "sigma") && node.arguments.size() == 4)
            result->kind = BoxKind::Summation;
        else if ((node.text == "limit" || node.text == "lim") &&
                 (node.arguments.size() == 3 || node.arguments.size() == 4))
            result->kind = BoxKind::Limit;
        else if ((node.text == "integrate" || node.text == "nintegrate") &&
                 (node.arguments.size() == 2 || node.arguments.size() == 4))
            result->kind =
                node.arguments.size() == 2 ? BoxKind::Integral : BoxKind::DefiniteIntegral;
        if (node.text == "array") {
            result->kind = BoxKind::Array;
            bool matrix = !node.arguments.empty();
            std::size_t columns = 0;
            for (const auto &arg : node.arguments) {
                if (arg->type != NodeType::FunctionCall || arg->text != "array" ||
                    arg->arguments.empty() || (columns && columns != arg->arguments.size())) {
                    matrix = false;
                    break;
                }
                columns = arg->arguments.size();
            }
            if (matrix && columns <= 8 && node.arguments.size() <= 8) {
                result->kind = BoxKind::Matrix;
                result->text = std::to_string(columns);
                for (const auto &row : node.arguments)
                    for (const auto &cell : row->arguments)
                        result->children.push_back(
                            rowOf(boxFromAst(*cell, compactGroups, knownNames)));
                return result;
            }
        }
        result->text = node.text;
        for (const auto &arg : node.arguments)
            result->children.push_back(rowOf(boxFromAst(*arg, compactGroups, knownNames)));
    } else {
        // Explicit grouping preserves meaning for nested subtraction, products and unary
        // operations.
        result->kind = BoxKind::Parentheses;
        auto row = std::make_unique<MathBox>();
        if (node.type == NodeType::BinaryOperation) {
            auto left = boxFromAst(*node.left, compactGroups, knownNames);
            const bool sameSum = (node.text == "+" || node.text == "-") &&
                                 (node.left->text == "+" || node.left->text == "-");
            const bool sameProduct = node.text == "*" && node.left->text == "*";
            // Only unwrap a left-associative prefix. The right side keeps its
            // grouping, including subtraction and floating-point association.
            if (compactGroups && node.left->type == NodeType::BinaryOperation &&
                (sameSum || sameProduct) && left->kind == BoxKind::Parentheses &&
                left->children.size() == 1) {
                for (auto &item : left->children.front()->children)
                    row->children.push_back(std::move(item));
            } else
                row->children.push_back(std::move(left));
        }
        row->children.push_back(std::make_unique<MathBox>(BoxKind::Text, node.text));
        row->children.push_back(
            boxFromAst(node.type == NodeType::BinaryOperation ? *node.right : *node.left,
                       compactGroups, knownNames));
        result->children.push_back(std::move(row));
    }
    return result;
}
std::unique_ptr<MathBox> boxFromResult(const AstNode &node, bool arbitraryConstant) {
    auto result = boxFromAst(node);
    if (!arbitraryConstant)
        return result;
    auto row = std::make_unique<MathBox>();
    row->children.push_back(std::move(result));
    row->children.push_back(std::make_unique<MathBox>(BoxKind::Text, " + "));
    row->children.push_back(std::make_unique<MathBox>(BoxKind::IntegrationConstant));
    return row;
}
std::unique_ptr<AstNode> astFromBox(const MathBox &box, bool preserveIdentifiers,
                                    const std::vector<std::string> &knownNames) {
    if (box.kind == BoxKind::IntegrationConstant)
        throw std::invalid_argument("An arbitrary integration constant is a result annotation");
    if (box.kind == BoxKind::Row)
        return parseRow(box, preserveIdentifiers, knownNames);
    if (box.kind == BoxKind::Text)
        return Parser(tokenize(box.text, preserveIdentifiers, knownNames),
                      preserveIdentifiers ? 16 : 128)
            .parse();
    auto child = [&](std::size_t i) {
        return astFromBox(*box.children.at(i), preserveIdentifiers, knownNames);
    };
    if (box.kind == BoxKind::Fraction || box.kind == BoxKind::Power)
        return AstNode::makeBinary(box.kind == BoxKind::Fraction ? "/" : "^", child(0), child(1));
    if (box.kind == BoxKind::Parentheses)
        return child(0);
    if (box.kind == BoxKind::Matrix) {
        const auto columns = std::stoul(box.text);
        if (!columns || columns > 8 || box.children.empty() || box.children.size() % columns)
            throw std::invalid_argument("Invalid matrix editor shape");
        std::vector<std::unique_ptr<AstNode>> rows;
        for (std::size_t i = 0; i < box.children.size(); i += columns) {
            std::vector<std::unique_ptr<AstNode>> cells;
            for (std::size_t column = 0; column < columns; ++column)
                cells.push_back(child(i + column));
            rows.push_back(AstNode::makeFunction("array", std::move(cells)));
        }
        return AstNode::makeFunction("array", std::move(rows));
    }
    std::vector<std::unique_ptr<AstNode>> args;
    for (const auto &item : box.children)
        args.push_back(astFromBox(*item, preserveIdentifiers, knownNames));
    const char *name = box.kind == BoxKind::Array         ? "array"
                       : box.kind == BoxKind::Root        ? "sqrt"
                       : box.kind == BoxKind::Combination ? "ncr"
                       : box.kind == BoxKind::Permutation ? "npr"
                       : box.kind == BoxKind::Derivative  ? (box.text == "ndiff" ? "ndiff" : "diff")
                       : box.kind == BoxKind::PartialDerivative ? "partial"
                       : box.kind == BoxKind::DoubleIntegral    ? "doubleintegrate"
                       : box.kind == BoxKind::Summation ? (box.text == "sigma" ? "sigma" : "sum")
                       : box.kind == BoxKind::Limit     ? (box.text == "lim" ? "lim" : "limit")
                       : box.kind == BoxKind::Integral || box.kind == BoxKind::DefiniteIntegral ||
                               box.kind == BoxKind::IntegralWithConstant
                           ? (box.text == "nintegrate" ? "nintegrate" : "integrate")
                           : nullptr;
    return AstNode::makeFunction(name ? name : box.text, std::move(args));
}
MathEditor::MathEditor() : root_(std::make_unique<MathBox>()), row_(root_.get()) {}
namespace {
std::unique_ptr<MathBox> copyBox(const MathBox &box) {
    auto copy = std::make_unique<MathBox>(box.kind, box.text);
    copy->id = box.id;
    for (const auto &child : box.children)
        copy->children.push_back(copyBox(*child));
    return copy;
}
std::string draftSource(const MathBox &box) {
    if (box.kind == BoxKind::Text)
        return box.text;
    auto child = [&](std::size_t i) { return draftSource(*box.children.at(i)); };
    if (box.kind == BoxKind::Row) {
        std::string out;
        for (const auto &item : box.children) {
            // Match parseRow's implicit multiplication before a structured slot.
            if (item->kind != BoxKind::Text && !out.empty() &&
                ((out.back() >= 'a' && out.back() <= 'z') ||
                 (out.back() >= 'A' && out.back() <= 'Z')))
                out += '*';
            out += draftSource(*item);
        }
        return out;
    }
    if (box.kind == BoxKind::Parentheses)
        return "(" + child(0) + ")";
    if (box.kind == BoxKind::Fraction || box.kind == BoxKind::Power)
        return "((" + child(0) + ")" + (box.kind == BoxKind::Fraction ? "/" : "^") + "(" +
               child(1) + "))";
    if (box.kind == BoxKind::Matrix) {
        const auto columns = std::stoul(box.text);
        std::string out = "[";
        for (std::size_t i = 0; i < box.children.size(); ++i) {
            if (i % columns == 0) {
                if (i)
                    out += ',';
                out += '[';
            } else
                out += ',';
            out += child(i);
            if (i % columns == columns - 1)
                out += ']';
        }
        return out + "]";
    }
    std::string name = box.text;
    if (box.kind == BoxKind::Root)
        name = "sqrt";
    else if (box.kind == BoxKind::Combination)
        name = "ncr";
    else if (box.kind == BoxKind::Permutation)
        name = "npr";
    else if (box.kind == BoxKind::Derivative)
        name = box.text == "ndiff" ? "ndiff" : "diff";
    else if (box.kind == BoxKind::PartialDerivative)
        name = "partial";
    else if (box.kind == BoxKind::DoubleIntegral)
        name = "doubleintegrate";
    else if (box.kind == BoxKind::Summation)
        name = box.text == "sigma" ? "sigma" : "sum";
    else if (box.kind == BoxKind::Limit)
        name = box.text == "lim" ? "lim" : "limit";
    else if (box.kind == BoxKind::Integral || box.kind == BoxKind::IntegralWithConstant ||
             box.kind == BoxKind::DefiniteIntegral)
        name = box.text == "nintegrate" ? "nintegrate" : "integrate";
    std::string out = box.kind == BoxKind::Array ? "[" : name + "(";
    for (std::size_t i = 0; i < box.children.size(); ++i) {
        if (i)
            out += ',';
        out += child(i);
    }
    return out + (box.kind == BoxKind::Array ? "]" : ")");
}
}
MathEditor::MathEditor(const MathEditor &other)
    : root_(copyBox(*other.root_)), row_(findRow(*root_, other.row_->id)), offset_(other.offset_),
      maxBoxes_(other.maxBoxes_), preserveIdentifiers_(other.preserveIdentifiers_),
      namedMemoryNames_(other.namedMemoryNames_) {}
MathEditor &MathEditor::operator=(const MathEditor &other) {
    if (this != &other) {
        MathEditor copy(other);
        *this = std::move(copy);
    }
    return *this;
}
std::string MathEditor::sourceText() const {
    return draftSource(*root_);
}
void MathEditor::load(const AstNode &ast, bool characterStops) {
    auto candidate = rowOf(boxFromAst(ast, preserveIdentifiers_, namedMemoryNames()));
    if (characterStops) {
        std::vector<MathBox *> pending{candidate.get()};
        while (!pending.empty()) {
            auto *node = pending.back();
            pending.pop_back();
            if (node->kind == BoxKind::Row) {
                std::vector<std::unique_ptr<MathBox>> parts;
                for (auto &item : node->children) {
                    if (item->kind == BoxKind::Row) {
                        for (auto &part : item->children)
                            parts.push_back(std::move(part));
                    } else if (item->kind == BoxKind::Text && item->text.size() > 1 &&
                               item->text != "theta" && item->text != "pi") {
                        for (std::size_t at = 0; at < item->text.size();) {
                            const auto ch = language::readUtf8(item->text, at);
                            if (!ch.bytes)
                                throw std::invalid_argument("Invalid UTF-8 in editor AST");
                            parts.push_back(std::make_unique<MathBox>(
                                BoxKind::Text, item->text.substr(at, ch.bytes)));
                            at += ch.bytes;
                        }
                    } else
                        parts.push_back(std::move(item));
                }
                node->children = std::move(parts);
            }
            for (auto &item : node->children)
                pending.push_back(item.get());
        }
    }
    if (countBoxes(*candidate) > maxBoxes_)
        throw std::length_error("Editor node limit exceeded");
    root_ = std::move(candidate);
    row_ = root_.get();
    offset_ = row_->children.size();
}
void MathEditor::insert(const std::string &text) {
    if (insertFunction(text))
        return;
    insertLiteral(text);
}
void MathEditor::insertLiteral(const std::string &text) {
    std::size_t characters = 0;
    for (std::size_t at = 0; at < text.size();) {
        const auto ch = language::readUtf8(text, at);
        if (!ch.bytes)
            throw std::invalid_argument("Invalid UTF-8 math input");
        if ((ch.codepoint < 32 || (ch.codepoint > 126 && !language::isGreekLetter(ch.codepoint))) ||
            ch.codepoint == '\\')
            throw std::invalid_argument("Use ASCII or Greek math keys, not LaTeX");
        ++characters;
        at += ch.bytes;
    }
    if (characters > maxBoxes_ || countBoxes(*root_) + characters > maxBoxes_)
        throw std::length_error("Editor node limit exceeded");
    // One Unicode codepoint per cursor stop. Structured keys supply roots/fractions.
    for (std::size_t at = 0; at < text.size();) {
        const auto ch = language::readUtf8(text, at);
        row_->children.insert(row_->children.begin() + offset_,
                              std::make_unique<MathBox>(BoxKind::Text, text.substr(at, ch.bytes)));
        ++offset_;
        at += ch.bytes;
    }
}
bool MathEditor::insertFunction(const std::string &entered, std::size_t slots) {
    std::string name = entered;
    if (name == "nCr" || name == "nCn")
        name = "ncr";
    if (name == "nPr" || name == "nPn")
        name = "npr";
    const bool summation = name == "sigma";
    const bool limit = name == "limit" || name == "lim";
    if (summation || limit || name == "sum") {
        if (!slots)
            slots = summation ? 4 : limit ? 3 : 1;
        if ((summation && slots != 4) || (limit && slots != 3 && slots != 4) ||
            (name == "sum" && slots != 1 && slots != 4))
            throw std::invalid_argument("Invalid function template slot count");
        if (summation || limit || (name == "sum" && slots == 4)) {
            structure(limit ? BoxKind::Limit : BoxKind::Summation, slots);
            parentOf(*root_, row_)->text = name;
            return true;
        }
    }
    std::size_t minimum = 0;
    for (const auto &command : commandCatalog())
        if (name == command.name) {
            const std::string signature(command.signature);
            const auto begin = signature.find('('), optional = signature.find("[,");
            const auto end = optional == std::string::npos ? signature.rfind(')') : optional;
            if (end > begin + 1) {
                minimum = 1;
                int depth = 0;
                for (auto ch : signature.substr(begin + 1, end - begin - 1)) {
                    if (ch == '[' || ch == '(')
                        ++depth;
                    else if (ch == ']' || ch == ')')
                        --depth;
                    else if (ch == ',' && depth == 0)
                        ++minimum;
                }
            }
            break;
        }
    for (auto unary : {"sin", "cos", "tan", "asin", "acos", "atan", "sinh", "cosh", "tanh", "sqrt",
                       "exp", "ln", "log", "abs"})
        if (name == unary)
            minimum = 1;
    if (name == "complex")
        minimum = 2;
    if (!minimum)
        return false;
    if (!slots)
        slots = minimum;
    if (slots < minimum || slots > 8)
        throw std::invalid_argument("Invalid function template slot count");
    BoxKind kind = BoxKind::Function;
    if (name == "sqrt" && slots == 1)
        kind = BoxKind::Root;
    else if (name == "diff" || name == "ndiff")
        kind = BoxKind::Derivative;
    else if (name == "partial")
        kind = BoxKind::PartialDerivative;
    else if (name == "integrate")
        kind = slots == 2   ? BoxKind::Integral
               : slots == 3 ? BoxKind::IntegralWithConstant
               : slots == 4 ? BoxKind::DefiniteIntegral
                            : BoxKind::Function;
    else if (name == "nintegrate" && slots == 4)
        kind = BoxKind::DefiniteIntegral;
    else if (name == "doubleintegrate" && (slots == 3 || slots == 7))
        kind = BoxKind::DoubleIntegral;
    else if (name == "ncr" && slots == 2)
        kind = BoxKind::Combination;
    else if (name == "npr" && slots == 2)
        kind = BoxKind::Permutation;
    structure(kind, slots);
    parentOf(*root_, row_)->text = name;
    return true;
}
void MathEditor::structure(BoxKind kind, std::size_t slots) {
    if (countBoxes(*root_) + slots + 1 > maxBoxes_)
        throw std::length_error("Editor node limit exceeded");
    std::size_t depth = 0;
    for (auto *node = row_; node; node = parentOf(*root_, node))
        ++depth;
    if (depth >= 30)
        throw std::length_error("Editor nesting limit exceeded");
    auto box = std::make_unique<MathBox>(kind);
    for (std::size_t i = 0; i < slots; ++i)
        box->children.push_back(std::make_unique<MathBox>());
    auto *first = box->children.front().get();
    row_->children.insert(row_->children.begin() + offset_, std::move(box));
    row_ = first;
    offset_ = 0;
}
void MathEditor::horizontal(bool right) {
    // Definite-integral slots are visually arranged as bounds above/below the
    // integral sign, followed by the body and differential variable.
    auto *structuredParent = parentOf(*root_, row_);
    if (structuredParent && structuredParent->kind == BoxKind::DefiniteIntegral &&
        structuredParent->children.size() == 4) {
        const auto slot = indexOf(*structuredParent, row_);
        auto enter = [&](std::size_t target, std::size_t position) {
            row_ = structuredParent->children[target].get();
            offset_ = std::min(position, row_->children.size());
        };
        if (right && offset_ == row_->children.size()) {
            if (slot == 0) {
                enter(1, 0); // body → d-variable
                return;
            }
            if (slot == 2 || slot == 3) {
                enter(0, 0); // either bound → body
                return;
            }
            if (slot == 1) {
                auto *outer = parentOf(*root_, structuredParent);
                if (outer && outer->kind == BoxKind::Row) {
                    row_ = outer;
                    offset_ = indexOf(*outer, structuredParent) + 1;
                    return;
                }
            }
        } else if (!right && offset_ == 0) {
            if (slot == 0) {
                enter(2, structuredParent->children[2]->children.size()); // body → lower bound
                return;
            }
            if (slot == 1) {
                enter(0, structuredParent->children[0]->children.size()); // d-variable → body end
                return;
            }
            // Both bounds sit to the left of the integrand. Leaving their
            // left edge exits the integral rather than jumping to d-variable.
            auto *outer = parentOf(*root_, structuredParent);
            if (outer && outer->kind == BoxKind::Row) {
                row_ = outer;
                offset_ = indexOf(*outer, structuredParent);
                return;
            }
        }
    }
    // A limit annotation reads from variable to target, optional direction,
    // then body. Preserve normal left/right movement while inside each field.
    if (structuredParent && structuredParent->kind == BoxKind::Limit &&
        structuredParent->children.size() >= 3) {
        const auto slot = indexOf(*structuredParent, row_);
        const auto lastAnnotation = structuredParent->children.size() - 1;
        auto enter = [&](std::size_t target, std::size_t position) {
            row_ = structuredParent->children[target].get();
            offset_ = std::min(position, row_->children.size());
        };
        if (right && offset_ == row_->children.size()) {
            if (slot == 0) {
                auto *outer = parentOf(*root_, structuredParent);
                if (outer && outer->kind == BoxKind::Row) {
                    row_ = outer;
                    offset_ = indexOf(*outer, structuredParent) + 1;
                    return;
                }
            } else {
                if (slot < lastAnnotation)
                    enter(slot + 1, 0);
                else
                    enter(0, 0);
                return;
            }
        } else if (!right && offset_ == 0) {
            if (slot == 0) {
                enter(lastAnnotation, structuredParent->children[lastAnnotation]->children.size());
                return;
            }
            if (slot > 1) {
                enter(slot - 1, structuredParent->children[slot - 1]->children.size());
                return;
            }
            auto *outer = parentOf(*root_, structuredParent);
            if (outer && outer->kind == BoxKind::Row) {
                row_ = outer;
                offset_ = indexOf(*outer, structuredParent);
                return;
            }
        }
    }
    if ((right && offset_ < row_->children.size()) || (!right && offset_ > 0)) {
        auto *box = row_->children[right ? offset_ : offset_ - 1].get();
        if (!box->children.empty()) {
            std::size_t entry = right ? 0 : box->children.size() - 1;
            // Enter the field nearest the caret on the screen, not the last
            // argument in the storage order (an integral's upper bound).
            if (!right && box->kind == BoxKind::DefiniteIntegral && box->children.size() == 4)
                entry = 1; // rightmost differential variable
            else if (!right && box->kind == BoxKind::Limit && box->children.size() >= 3)
                entry = 0; // rightmost limit body
            row_ = box->children[entry].get();
            offset_ = right ? 0 : row_->children.size();
        } else
            offset_ = right ? offset_ + 1 : offset_ - 1;
        return;
    }
    auto *parent = parentOf(*root_, row_);
    if (!parent)
        return;
    std::size_t index = indexOf(*parent, row_);
    if (right && index + 1 < parent->children.size()) {
        row_ = parent->children[index + 1].get();
        offset_ = 0;
    } else if (!right && index > 0) {
        row_ = parent->children[index - 1].get();
        offset_ = row_->children.size();
    } else {
        auto *outer = parentOf(*root_, parent);
        if (!outer || outer->kind != BoxKind::Row)
            return;
        offset_ = indexOf(*outer, parent) + (right ? 1 : 0);
        row_ = outer;
    }
}
void MathEditor::vertical(bool down) {
    auto *parent = parentOf(*root_, row_);
    if (!parent)
        return;
    std::size_t index;
    if (parent->kind == BoxKind::Matrix) {
        const auto columns = std::stoul(parent->text);
        const auto current = indexOf(*parent, row_);
        if (!columns || (down && current + columns >= parent->children.size()) ||
            (!down && current < columns))
            return;
        index = down ? current + columns : current - columns;
    } else if (parent->kind == BoxKind::DefiniteIntegral && parent->children.size() == 4) {
        const auto current = indexOf(*parent, row_);
        if (current == 0)
            index = down ? 2 : 3;
        else if (current == 2 || current == 3)
            index = down ? 2 : 3;
        else
            return;
    } else if (parent->kind == BoxKind::Limit && parent->children.size() >= 3) {
        const auto current = indexOf(*parent, row_);
        if (current == 0 && down)
            index = 1;
        else if (current > 0)
            index = 0;
        else
            return;
    } else if (parent->kind == BoxKind::Summation && parent->children.size() == 4)
        index = down ? 2 : 3;
    else if ((parent->kind == BoxKind::IntegralWithConstant ||
              parent->kind == BoxKind::DoubleIntegral || parent->kind == BoxKind::Derivative ||
              parent->kind == BoxKind::PartialDerivative) &&
             parent->children.size() > 2) {
        const auto current = indexOf(*parent, row_);
        index =
            down ? std::min(current + 1, parent->children.size() - 1) : (current ? current - 1 : 0);
    } else if (parent->children.size() == 2)
        index = parent->kind == BoxKind::Power ? (down ? 0 : 1) : (down ? 1 : 0);
    else
        return;
    row_ = parent->children[index].get();
    offset_ = std::min(offset_, row_->children.size());
}
void MathEditor::key(Key key) {
    switch (key) {
    case Key::Clear:
        root_ = std::make_unique<MathBox>();
        row_ = root_.get();
        offset_ = 0;
        break;
    case Key::Left:
        horizontal(false);
        break;
    case Key::Right:
        horizontal(true);
        break;
    case Key::Up:
        vertical(false);
        break;
    case Key::Down:
        vertical(true);
        break;
    case Key::Backspace:
        if (offset_ > 0) {
            row_->children.erase(row_->children.begin() + offset_ - 1);
            --offset_;
        } else
            horizontal(false);
        break;
    case Key::Fraction:
        structure(BoxKind::Fraction, 2);
        break;
    case Key::Power:
        structure(BoxKind::Power, 2);
        break;
    case Key::Square:
        squarePrevious();
        break;
    case Key::ScientificNotation:
        scientificNotation();
        break;
    case Key::Root:
        structure(BoxKind::Root, 1);
        break;
    case Key::Derivative:
        structure(BoxKind::Derivative, 2);
        break;
    case Key::PartialDerivative:
        structure(BoxKind::PartialDerivative, 2);
        break;
    case Key::Integral:
        structure(BoxKind::Integral, 2);
        break;
    case Key::DefiniteIntegral:
        structure(BoxKind::DefiniteIntegral, 4);
        break;
    case Key::Parentheses:
        structure(BoxKind::Parentheses, 1);
        break;
    }
}
void MathEditor::scientificNotation() {
    if (countBoxes(*root_) + 7 > maxBoxes_)
        throw std::length_error("Editor node limit exceeded");
    std::size_t depth = 0;
    for (auto *node = row_; node; node = parentOf(*root_, node))
        ++depth;
    if (depth >= 30)
        throw std::length_error("Editor nesting limit exceeded");
    bool multiply = false;
    if (offset_) {
        const auto &last = *row_->children[offset_ - 1];
        if (last.kind != BoxKind::Text)
            multiply = true;
        else if (!last.text.empty()) {
            const char ch = last.text.back();
            multiply = (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'z') ||
                       (ch >= 'A' && ch <= 'Z') || ch == ')' || ch == ']' || ch == '.' ||
                       language::containsGreek(last.text);
        }
    }
    // A multiplication followed by a power with a filled base and empty exponent.
    if (multiply)
        insert("*");
    structure(BoxKind::Power, 2);
    insert("10");
    vertical(false);
}
void MathEditor::squarePrevious() {
    std::size_t depth = 0;
    for (auto *node = row_; node; node = parentOf(*root_, node))
        ++depth;
    if (depth >= 30)
        throw std::length_error("Editor nesting limit exceeded");
    std::size_t begin = offset_, textStart = 0;
    std::string block;
    bool structured = offset_ && row_->children[offset_ - 1]->kind != BoxKind::Text;
    if (structured)
        begin = offset_ - 1;
    else {
        while (begin && row_->children[begin - 1]->kind == BoxKind::Text)
            --begin;
        for (std::size_t i = begin; i < offset_; ++i)
            block += row_->children[i]->text;
        auto tokens = tokenize(block, preserveIdentifiers_, namedMemoryNames());
        if (tokens.size() > 1) {
            std::size_t last = tokens.size() - 2, first = last;
            const auto type = tokens[last].type;
            if (type == TokenType::RightParen || type == TokenType::RightBracket) {
                int nesting = 0;
                bool found = false;
                for (std::size_t i = last + 1; i-- > 0;) {
                    if (tokens[i].type == TokenType::RightParen ||
                        tokens[i].type == TokenType::RightBracket)
                        ++nesting;
                    else if (tokens[i].type == TokenType::LeftParen ||
                             tokens[i].type == TokenType::LeftBracket) {
                        if (--nesting == 0) {
                            first = i;
                            found = true;
                            break;
                        }
                    }
                }
                if (!found)
                    throw std::invalid_argument("Unmatched group before square");
                if (first && tokens[first].type == TokenType::LeftParen &&
                    tokens[first - 1].type == TokenType::Identifier)
                    --first;
                textStart = tokens[first].position;
            } else if (type == TokenType::Number || type == TokenType::Identifier)
                textStart = tokens[last].position;
            else
                textStart = block.size();
        } else
            textStart = block.size();
    }
    std::size_t characters = 0;
    for (std::size_t at = 0; at < block.size(); ++characters) {
        const auto ch = language::readUtf8(block, at);
        if (!ch.bytes)
            throw std::invalid_argument("Invalid UTF-8 before square");
        at += ch.bytes;
    }
    const auto predicted = countBoxes(*root_) + 4 - (structured ? 0 : offset_ - begin) + characters;
    if (predicted > maxBoxes_)
        throw std::length_error("Editor node limit exceeded");
    auto power = std::make_unique<MathBox>(BoxKind::Power);
    auto base = std::make_unique<MathBox>();
    auto exponent = rowOf(std::make_unique<MathBox>(BoxKind::Text, "2"));
    if (structured)
        base->children.push_back(std::move(row_->children[begin]));
    else
        for (std::size_t i = textStart; i < block.size();) {
            const auto next = language::nextUtf8Offset(block, i);
            base->children.push_back(
                std::make_unique<MathBox>(BoxKind::Text, block.substr(i, next - i)));
            i = next;
        }
    const bool empty = base->children.empty();
    auto *baseRow = base.get();
    power->children.push_back(std::move(base));
    power->children.push_back(std::move(exponent));
    row_->children.erase(row_->children.begin() + begin, row_->children.begin() + offset_);
    offset_ = begin;
    for (std::size_t i = 0; i < textStart;) {
        const auto next = language::nextUtf8Offset(block, i);
        row_->children.insert(row_->children.begin() + offset_,
                              std::make_unique<MathBox>(BoxKind::Text, block.substr(i, next - i)));
        ++offset_;
        i = next;
    }
    row_->children.insert(row_->children.begin() + offset_, std::move(power));
    ++offset_;
    if (empty) {
        row_ = baseRow;
        offset_ = 0;
    }
}
bool MathEditor::select(std::uint64_t rowId, std::size_t offset) {
    auto *found = findRow(*root_, rowId);
    if (!found || offset > found->children.size())
        return false;
    row_ = found;
    offset_ = offset;
    return true;
}
std::unique_ptr<AstNode> MathEditor::expression() const {
    return astFromBox(*root_, preserveIdentifiers_, namedMemoryNames());
}
} // namespace dentaku::ui
