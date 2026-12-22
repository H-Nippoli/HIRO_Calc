#include "array_math.hpp"
#include "../symbolic/ast_utils.hpp"
#include <stdexcept>
#include <cmath>
#include <utility>

namespace dentaku::array {
bool isArray(const AstNode &node) {
    return node.type == NodeType::FunctionCall && node.text == "array";
}
namespace {
struct Shape {
    std::size_t rows, columns;
    bool matrix;
};
Shape shape(const AstNode &node) {
    if (!isArray(node) || node.arguments.empty())
        throw std::runtime_error("Expected a nonempty vector or matrix");
    const bool matrix = isArray(*node.arguments[0]);
    const std::size_t rows = matrix ? node.arguments.size() : 1;
    const std::size_t columns =
        matrix ? node.arguments[0]->arguments.size() : node.arguments.size();
    if (!columns || rows > 8 || columns > (matrix ? 8u : 64u) || rows * columns > 64)
        throw std::length_error("Array resource limit: 64 elements, matrices up to 8x8");
    for (const auto &entry : node.arguments) {
        if (isArray(*entry) != matrix)
            throw std::runtime_error("Array cannot mix scalars and rows");
        if (matrix) {
            if (entry->arguments.size() != columns)
                throw std::runtime_error("Matrix rows must have the same length");
            for (const auto &cell : entry->arguments)
                if (isArray(*cell))
                    throw std::runtime_error("Only vectors and 2D matrices are supported");
        }
    }
    return {rows, columns, matrix};
}
const AstNode &cell(const AstNode &node, const Shape &s, std::size_t row, std::size_t column) {
    return s.matrix ? *node.arguments[row]->arguments[column] : *node.arguments[column];
}
template <class F> std::unique_ptr<AstNode> generate(const Shape &s, F makeCell) {
    std::vector<std::unique_ptr<AstNode>> rows;
    for (std::size_t row = 0; row < s.rows; ++row) {
        std::vector<std::unique_ptr<AstNode>> cells;
        cells.reserve(s.columns);
        for (std::size_t column = 0; column < s.columns; ++column)
            cells.push_back(makeCell(row, column));
        if (!s.matrix)
            return AstNode::makeFunction("array", std::move(cells));
        rows.push_back(AstNode::makeFunction("array", std::move(cells)));
    }
    return AstNode::makeFunction("array", std::move(rows));
}
std::unique_ptr<AstNode> operation(const std::string &op, const AstNode &a, const AstNode &b,
                                   const ScalarEvaluator &scalar) {
    if (op == "/" && b.type == NodeType::Number && b.numberValue.toDouble() == 0)
        throw std::runtime_error("Division by zero");
    // Numeric matrix kernels avoid the symbolic polynomial/canonical pipeline.
    if (a.type == NodeType::Number && b.type == NodeType::Number) {
        if (a.numberValue.isExact() && b.numberValue.isExact()) {
            const auto &left = a.numberValue.rational(), &right = b.numberValue.rational();
            return AstNode::makeRational(op == "+"   ? left + right
                                         : op == "-" ? left - right
                                         : op == "*" ? left * right
                                                     : left / right);
        }
        const double left = a.numberValue.toDouble(), right = b.numberValue.toDouble();
        const double value = op == "+"   ? left + right
                             : op == "-" ? left - right
                             : op == "*" ? left * right
                                         : left / right;
        if (!std::isfinite(value))
            throw std::runtime_error("Array numeric overflow");
        return AstNode::makeApproximate(value);
    }
    return scalar(*AstNode::makeBinary(op, cloneAst(a), cloneAst(b)));
}
std::unique_ptr<AstNode> elementwise(const std::string &op, const AstNode &a, const AstNode &b,
                                     const ScalarEvaluator &scalar) {
    const auto as = shape(a), bs = shape(b);
    if (as.rows != bs.rows || as.columns != bs.columns || as.matrix != bs.matrix)
        throw std::runtime_error("Array dimensions must match");
    return generate(as, [&](std::size_t row, std::size_t column) {
        return operation(op, cell(a, as, row, column), cell(b, bs, row, column), scalar);
    });
}
std::unique_ptr<AstNode> determinant(const AstNode &matrix, const Shape &s,
                                     const ScalarEvaluator &scalar) {
    if (!s.matrix || s.rows != s.columns)
        throw std::runtime_error("det() requires a square matrix up to 8x8");
    // Minors over column subsets: O(n*2^n) scalar operations and at most 256 states.
    // No division or pivot assumptions, including singular/symbolic/complex matrices.
    const std::size_t count = std::size_t(1) << s.rows;
    bool numeric = true, exact = true;
    for (const auto &row : matrix.arguments)
        for (const auto &entry : row->arguments) {
            numeric = numeric && entry->type == NodeType::Number;
            exact = exact && entry->type == NodeType::Number && entry->numberValue.isExact();
        }
    if (numeric) {
        // Plain scalar values avoid allocating 256 intermediate ASTs on S3.
        auto compute = [&](auto one, auto value) {
            using Value = decltype(one);
            std::vector<Value> minors(count);
            minors[0] = one;
            for (std::size_t mask = 1; mask < count; ++mask) {
                std::size_t rows = 0;
                for (auto bits = mask; bits; bits >>= 1)
                    rows += bits & 1;
                Value sum{};
                std::size_t position = 0;
                for (std::size_t column = 0; column < s.columns; ++column) {
                    const auto bit = std::size_t(1) << column;
                    if (!(mask & bit))
                        continue;
                    const auto term = value(cell(matrix, s, rows - 1, column)) * minors[mask ^ bit];
                    if ((rows - 1 + position) % 2)
                        sum -= term;
                    else
                        sum += term;
                    ++position;
                }
                minors[mask] = std::move(sum);
            }
            return minors.back();
        };
        if (exact)
            return AstNode::makeRational(compute(
                Rational(1), [](const AstNode &entry) { return entry.numberValue.rational(); }));
        const double result =
            compute(1., [](const AstNode &entry) { return entry.numberValue.toDouble(); });
        if (!std::isfinite(result))
            throw std::runtime_error("Determinant numeric overflow");
        return AstNode::makeApproximate(result);
    }
    std::vector<std::unique_ptr<AstNode>> minors(count);
    minors[0] = AstNode::makeInteger(1);
    std::size_t retainedNodes = 1;
    auto account = [&](const AstNode &root) {
        std::vector<const AstNode *> pending{&root};
        std::size_t nodes = 0;
        while (!pending.empty()) {
            const auto *node = pending.back();
            pending.pop_back();
            if (++nodes > 8192 - retainedNodes)
                throw std::length_error("Symbolic determinant resource limit");
            if (node->left)
                pending.push_back(node->left.get());
            if (node->right)
                pending.push_back(node->right.get());
            for (const auto &arg : node->arguments)
                pending.push_back(arg.get());
        }
        return nodes;
    };
    for (std::size_t mask = 1; mask < count; ++mask) {
        std::size_t rows = 0;
        for (auto bits = mask; bits; bits >>= 1)
            rows += bits & 1;
        auto sum = AstNode::makeInteger(0);
        std::size_t position = 0;
        for (std::size_t column = 0; column < s.columns; ++column) {
            const auto bit = std::size_t(1) << column;
            if (!(mask & bit))
                continue;
            const auto &entry = cell(matrix, s, rows - 1, column), &minor = *minors[mask ^ bit];
            auto zero = [](const AstNode &value) {
                return value.type == NodeType::Number && value.numberValue.isExact() &&
                       value.numberValue.rational().isZero();
            };
            if (zero(entry) || zero(minor)) {
                ++position;
                continue;
            }
            auto term = operation("*", entry, minor, scalar);
            sum = operation((rows - 1 + position) % 2 ? "-" : "+", *sum, *term, scalar);
            ++position;
        }
        retainedNodes += account(*sum);
        minors[mask] = std::move(sum);
    }
    return std::move(minors.back());
}
}
std::unique_ptr<AstNode> negate(const AstNode &node, const ScalarEvaluator &scalar) {
    const auto s = shape(node);
    return generate(s, [&](std::size_t row, std::size_t column) {
        return scalar(*AstNode::makeUnary("-", cloneAst(cell(node, s, row, column))));
    });
}
std::unique_ptr<AstNode> binary(const std::string &op, const AstNode &a, const AstNode &b,
                                const ScalarEvaluator &scalar) {
    const bool aa = isArray(a), ba = isArray(b);
    if (aa && ba) {
        if (op == "+" || op == "-")
            return elementwise(op, a, b, scalar);
        if (op != "*")
            throw std::runtime_error("Array division/power is unsupported; use a scalar divisor");
        const auto as = shape(a), bs = shape(b);
        const std::size_t inner = as.columns;
        const std::size_t rightRows = bs.matrix ? bs.rows : bs.columns;
        if (inner != rightRows)
            throw std::runtime_error("Matrix product dimensions do not match");
        const auto sum = [&](std::size_t row, std::size_t column) {
            auto result = AstNode::makeInteger(0);
            for (std::size_t k = 0; k < inner; ++k) {
                auto product =
                    operation("*", cell(a, as, row, k),
                              cell(b, bs, bs.matrix ? k : 0, bs.matrix ? column : k), scalar);
                result = operation("+", *result, *product, scalar);
            }
            return result;
        };
        if (!as.matrix && !bs.matrix)
            return sum(0, 0);
        if (as.matrix && !bs.matrix)
            return generate({1, as.rows, false},
                            [&](std::size_t, std::size_t row) { return sum(row, 0); });
        Shape output{as.rows, bs.columns, as.matrix};
        if (output.rows * output.columns > 64)
            throw std::length_error("Array resource limit: result exceeds 64 elements");
        return generate(output, sum);
    }
    const auto &array = aa ? a : b;
    const auto &number = aa ? b : a;
    if (op != "*" && !(op == "/" && aa))
        throw std::runtime_error(
            "Only scalar multiplication and array/scalar division are supported");
    const auto s = shape(array);
    return generate(s, [&](std::size_t row, std::size_t column) {
        return operation(op, cell(array, s, row, column), number, scalar);
    });
}
std::unique_ptr<AstNode> evaluate(const AstNode &node, const ScalarEvaluator &scalar) {
    if (node.text == "array") {
        std::vector<std::unique_ptr<AstNode>> entries;
        for (const auto &arg : node.arguments)
            entries.push_back(scalar(*arg));
        auto result = AstNode::makeFunction("array", std::move(entries));
        shape(*result);
        return result;
    }
    const bool transpose = node.text == "transpose",
               det = node.text == "det" || node.text == "determinant";
    if (node.arguments.size() != (transpose || det ? 1u : 2u))
        throw std::runtime_error(node.text + "() has the wrong number of arguments");
    auto left = scalar(*node.arguments[0]);
    const auto s = shape(*left);
    if (det)
        return determinant(*left, s, scalar);
    if (transpose && s.columns > 8)
        throw std::length_error("Transpose result exceeds the 8x8 matrix limit");
    if (transpose)
        return generate({s.columns, s.rows, true}, [&](std::size_t row, std::size_t column) {
            return cloneAst(cell(*left, s, column, row));
        });
    auto right = scalar(*node.arguments[1]);
    if (node.text == "dot") {
        if (s.matrix || shape(*right).matrix)
            throw std::runtime_error("dot() requires two vectors");
        return binary("*", *left, *right, scalar);
    }
    return elementwise("*", *left, *right, scalar);
}
} // namespace dentaku::array
