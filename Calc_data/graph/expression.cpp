#include "expression.hpp"
#include "core/symbolic/ast_utils.hpp"
#include "core/evaluator.hpp"
#include <cmath>
#include <stdexcept>

namespace dentaku::graph {
namespace {
bool isCommand(const AstNode &node) {
    return node.type == NodeType::FunctionCall &&
           (node.text == "diff" || node.text == "partial" || node.text == "doubleintegrate" ||
            node.text == "ndiff" || node.text == "integrate" || node.text == "simplify" ||
            node.text == "expand" || node.text == "canonical" || node.text == "refine");
}

std::unique_ptr<AstNode> substitute(const AstNode &node, const std::string &variable,
                                    const AstNode &value) {
    if (node.type == NodeType::Variable && node.text == variable)
        return cloneAst(value);
    auto result = std::make_unique<AstNode>();
    result->type = node.type;
    result->text = node.text;
    result->numberValue = node.numberValue;
    if (node.left)
        result->left = substitute(*node.left, variable, value);
    if (node.right)
        result->right = substitute(*node.right, variable, value);
    for (std::size_t i = 0; i < node.arguments.size(); ++i)
        result->arguments.push_back(substitute(*node.arguments[i], variable, value));
    return result;
}

bool constant(const AstNode &node) {
    if (node.type == NodeType::Variable && node.text != "pi" && node.text != "e")
        return false;
    if (node.left && !constant(*node.left))
        return false;
    if (node.right && !constant(*node.right))
        return false;
    for (const auto &argument : node.arguments)
        if (!argument || !constant(*argument))
            return false;
    return true;
}
// Variable bounds use the primitive only when the integrand has no real-domain
// gaps. In particular, F(b)-F(a) must not silently bridge a pole or branch cut.
bool continuousOnRealLine(const AstNode &node) {
    if (constant(node)) {
        try {
            return std::isfinite(evaluateAst(node, {}, AngleMode::Radians));
        } catch (...) {
            return false;
        }
    }
    if (node.type == NodeType::Variable)
        return true;
    if (node.type == NodeType::UnaryOperation)
        return node.left && continuousOnRealLine(*node.left);
    if (node.type == NodeType::BinaryOperation && node.left && node.right) {
        if (!continuousOnRealLine(*node.left))
            return false;
        if (node.text == "/" && constant(*node.right)) {
            try {
                const double value = evaluateAst(*node.right, {}, AngleMode::Radians);
                return std::isfinite(value) && value != 0;
            } catch (...) {
                return false;
            }
        }
        if (node.text == "^" && constant(*node.right)) {
            try {
                const double n = evaluateAst(*node.right, {}, AngleMode::Radians);
                return std::isfinite(n) && n >= 0 && std::floor(n) == n;
            } catch (...) {
                return false;
            }
        }
        return (node.text == "+" || node.text == "-" || node.text == "*") &&
               continuousOnRealLine(*node.right);
    }
    return node.type == NodeType::FunctionCall && node.arguments.size() == 1 &&
           (node.text == "sin" || node.text == "cos" || node.text == "exp" || node.text == "sinh" ||
            node.text == "cosh" || node.text == "tanh" || node.text == "erf" ||
            node.text == "abs" || node.text == "atan") &&
           continuousOnRealLine(*node.arguments[0]);
}

std::unique_ptr<AstNode> resolve(const AstNode &node, CalculatorEngine &engine, unsigned depth,
                                 std::size_t &nodes) {
    if (depth > engine.limits().maxTreeDepth)
        throw std::length_error("Graph expression depth limit");
    if (++nodes > engine.limits().maxNodes)
        throw std::length_error("Graph expression node limit");
    auto result = std::make_unique<AstNode>();
    result->type = node.type;
    result->text = node.text;
    result->numberValue = node.numberValue;
    if (node.left)
        result->left = resolve(*node.left, engine, depth + 1, nodes);
    if (node.right)
        result->right = resolve(*node.right, engine, depth + 1, nodes);
    for (std::size_t i = 0; i < node.arguments.size(); ++i) {
        if (!node.arguments[i])
            throw std::invalid_argument("Missing graph function argument");
        result->arguments.push_back(resolve(*node.arguments[i], engine, depth + 1, nodes));
    }
    if (!isCommand(node))
        return result;

    const bool withConstant = node.text == "integrate" && node.arguments.size() == 3;
    const bool variableBounds =
        node.text == "integrate" && node.arguments.size() == 4 &&
        (!constant(*result->arguments[2]) || !constant(*result->arguments[3]));
    if (withConstant || variableBounds) {
        if (!node.arguments[1] || node.arguments[1]->type != NodeType::Variable)
            throw std::invalid_argument("Integral needs an integration variable");
        if (withConstant) {
            if (!constant(*result->arguments[2]))
                throw std::invalid_argument(
                    "Integration constant must be a finite constant expression");
            const double c = evaluateAst(*result->arguments[2], {}, AngleMode::Radians);
            if (!std::isfinite(c))
                throw std::invalid_argument("Integration constant must be finite");
        }
        if (variableBounds && !continuousOnRealLine(*result->arguments[0]))
            throw std::invalid_argument(
                "Variable integral bounds require a continuous real-domain integrand");
        // Obtain F(u) once, then construct F(upper)-F(lower). Bounds may depend
        // on the plot variable, e.g. integrate(sin(t),t,0,x).
        std::vector<std::unique_ptr<AstNode>> arguments;
        arguments.push_back(cloneAst(*result->arguments[0]));
        arguments.push_back(cloneAst(*result->arguments[1]));
        auto primitive =
            engine.executeAst(*AstNode::makeFunction("integrate", std::move(arguments)));
        if (!primitive)
            throw std::runtime_error(primitive.message());
        if (withConstant)
            return AstNode::makeBinary("+", std::move(primitive.value().resultAst),
                                       std::move(result->arguments[2]));
        const auto &ast = *primitive.value().resultAst;
        const auto &variable = node.arguments[1]->text;
        return AstNode::makeBinary("-", substitute(ast, variable, *result->arguments[3]),
                                   substitute(ast, variable, *result->arguments[2]));
    }
    auto calculated = engine.executeAst(*result);
    if (!calculated)
        throw std::runtime_error(calculated.message());
    return std::move(calculated.value().resultAst);
}
}

std::unique_ptr<AstNode> prepareGraphExpression(const AstNode &expression,
                                                CalculatorEngine &engine) {
    std::size_t nodes = 0;
    return resolve(expression, engine, 0, nodes);
}
}
