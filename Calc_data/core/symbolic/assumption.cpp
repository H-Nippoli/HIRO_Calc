#include "assumption.hpp"

#include "canonical.hpp"
#include "simplify.hpp"

#include <stdexcept>
#include <algorithm>
#include <utility>
#include <vector>

namespace {
bool isVariableSquared(const AstNode &node, const std::string &variable) {
    return node.type == NodeType::BinaryOperation && node.text == "^" && node.left && node.right &&
           node.left->type == NodeType::Variable && node.left->text == variable &&
           node.right->type == NodeType::Number && node.right->numberValue.isExact() &&
           node.right->numberValue.rational() == Rational(2);
}

std::unique_ptr<AstNode> makeAbsoluteValue(const std::string &variable) {
    std::vector<std::unique_ptr<AstNode>> arguments;
    arguments.push_back(AstNode::makeVariable(variable));
    return AstNode::makeFunction("abs", std::move(arguments));
}
}

VariableAssumption parseAssumption(const std::string &name) {
    if (name == "real")
        return VariableAssumption::Real;
    if (name == "positive")
        return VariableAssumption::Positive;
    if (name == "nonnegative")
        return VariableAssumption::NonNegative;
    if (name == "nonzero")
        return VariableAssumption::NonZero;
    if (name == "integer")
        return VariableAssumption::Integer;

    throw std::runtime_error("Unknown assumption: " + name);
}

std::unique_ptr<AstNode> refineWithAssumption(std::unique_ptr<AstNode> expression,
                                              const std::string &variable,
                                              VariableAssumption assumption) {
    if (!expression) {
        return nullptr;
    }

    if (expression->left) {
        expression->left = refineWithAssumption(std::move(expression->left), variable, assumption);
    }

    if (expression->right) {
        expression->right =
            refineWithAssumption(std::move(expression->right), variable, assumption);
    }

    for (auto &argument : expression->arguments) {
        argument = refineWithAssumption(std::move(argument), variable, assumption);
    }

    const bool isSquareRootOfSquare = expression->type == NodeType::FunctionCall &&
                                      expression->text == "sqrt" &&
                                      expression->arguments.size() == 1 &&
                                      isVariableSquared(*expression->arguments.front(), variable);

    if (isSquareRootOfSquare) {
        if (assumption == VariableAssumption::Positive ||
            assumption == VariableAssumption::NonNegative) {
            return AstNode::makeVariable(variable);
        }

        if (assumption == VariableAssumption::Real) {
            return makeAbsoluteValue(variable);
        }
    }

    const bool isSelfDivision =
        expression->type == NodeType::BinaryOperation && expression->text == "/" &&
        expression->left && expression->right && expression->left->type == NodeType::Variable &&
        expression->right->type == NodeType::Variable && expression->left->text == variable &&
        expression->right->text == variable;

    if (isSelfDivision && assumption == VariableAssumption::NonZero) {
        return AstNode::makeInteger(1);
    }

    return canonicalize(std::move(expression));
}

std::string assumptionName(VariableAssumption value) {
    switch (value) {
    case VariableAssumption::Real:
        return "real";
    case VariableAssumption::Positive:
        return "positive";
    case VariableAssumption::NonNegative:
        return "nonnegative";
    case VariableAssumption::NonZero:
        return "nonzero";
    case VariableAssumption::Integer:
        return "integer";
    }
    return "unknown";
}

void AssumptionContext::assume(const std::string &variable, VariableAssumption value) {
    auto &entries = values_[variable];
    entries.insert(value);
    if (value == VariableAssumption::Positive) {
        entries.insert(VariableAssumption::NonNegative);
        entries.insert(VariableAssumption::NonZero);
        entries.insert(VariableAssumption::Real);
    } else if (value == VariableAssumption::NonNegative) {
        entries.insert(VariableAssumption::Real);
    } else if (value == VariableAssumption::Integer) {
        entries.insert(VariableAssumption::Real);
    }
}
void AssumptionContext::forget(const std::string &variable) {
    values_.erase(variable);
}
void AssumptionContext::clear() {
    values_.clear();
}
bool AssumptionContext::has(const std::string &variable, VariableAssumption value) const {
    const auto it = values_.find(variable);
    return it != values_.end() && it->second.count(value) != 0;
}
std::vector<std::string> AssumptionContext::list() const {
    std::vector<std::string> out;
    for (const auto &pair : values_)
        for (const auto value : pair.second)
            out.push_back(pair.first + ":" + assumptionName(value));
    return out;
}
std::unique_ptr<AstNode> refineWithContext(std::unique_ptr<AstNode> expression,
                                           const AssumptionContext &context) {
    auto items = context.list();
    const auto priority = [](const std::string &item) {
        if (item.find(":positive") != std::string::npos)
            return 0;
        if (item.find(":nonnegative") != std::string::npos)
            return 1;
        if (item.find(":nonzero") != std::string::npos)
            return 2;
        if (item.find(":integer") != std::string::npos)
            return 3;
        return 4;
    };
    std::stable_sort(items.begin(), items.end(),
                     [&](const auto &a, const auto &b) { return priority(a) < priority(b); });
    for (const auto &item : items) {
        const auto pos = item.find(':');
        expression = refineWithAssumption(std::move(expression), item.substr(0, pos),
                                          parseAssumption(item.substr(pos + 1)));
    }
    return expression;
}
