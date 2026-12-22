#include "command_evaluator.hpp"
#include "../array/array_math.hpp"
#include "../scientific/scientific_commands.hpp"
#include "../scientific/transforms.hpp"
#include "command_catalog.hpp"
#include "../evaluator.hpp"
#include "../complex_evaluator.hpp"
#include "../polynomial/factor.hpp"
#include "../polynomial/polynomial_convert.hpp"
#include "../symbolic/ast_utils.hpp"
#include "../symbolic/derivative.hpp"
#include "../symbolic/simplify.hpp"
#include "../symbolic/canonical.hpp"
#include "../symbolic/assumption.hpp"
#include "../symbolic/integral.hpp"
#include "../symbolic/advanced_integral.hpp"
#include "../symbolic/numerical_integral.hpp"
#include "../symbolic/radical.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <set>
#include <stdexcept>

namespace {
const AstNode &argument(const AstNode &node, std::size_t index) {
    if (index >= node.arguments.size())
        throw std::runtime_error("Missing command argument");
    return *node.arguments[index];
}
std::string variableArgument(const AstNode &node, std::size_t index) {
    const auto &value = argument(node, index);
    if (value.type != NodeType::Variable)
        throw std::runtime_error("Expected variable argument");
    return value.text;
}
bool elementaryDerivativeInput(const AstNode &node) {
    if (node.type == NodeType::BinaryOperation && node.text != "+" && node.text != "-" &&
        node.text != "*" && node.text != "^")
        return false; // Division must keep evaluate()'s domain-condition tracking.
    if (node.type == NodeType::FunctionCall) {
        if (node.arguments.size() != 1 ||
            (node.text != "sin" && node.text != "cos" && node.text != "tan" && node.text != "exp" &&
             node.text != "ln" && node.text != "log" && node.text != "sqrt"))
            return false;
    }
    if (node.left && !elementaryDerivativeInput(*node.left))
        return false;
    if (node.right && !elementaryDerivativeInput(*node.right))
        return false;
    for (const auto &arg : node.arguments)
        if (!elementaryDerivativeInput(*arg))
            return false;
    return true;
}
Polynomial requirePolynomial(const AstNode &node, const std::string &variable) {
    auto polynomial = astToPolynomial(node, variable);
    if (!polynomial)
        throw std::runtime_error("Expression is not a polynomial in " + variable);
    return *polynomial;
}
bool globallyContinuousReal(const AstNode &node) {
    try {
        auto z = evaluateComplexAst(node, {}, AngleMode::Radians);
        return z.imag() == 0 && std::isfinite(z.real());
    } catch (const std::exception &) {
    }
    if (node.type == NodeType::Variable)
        return node.text != "i" && node.text != "inf";
    if (node.type == NodeType::UnaryOperation)
        return globallyContinuousReal(*node.left);
    if (node.type == NodeType::BinaryOperation) {
        if (!globallyContinuousReal(*node.left))
            return false;
        if (node.text == "/" || node.text == "^") {
            try {
                auto z = evaluateComplexAst(*node.right, {}, AngleMode::Radians);
                if (z.imag() != 0 || !std::isfinite(z.real()))
                    return false;
                return node.text == "/" ? z.real() != 0
                                        : z.real() >= 0 && z.real() == std::floor(z.real());
            } catch (const std::exception &) {
                return false;
            }
        }
        return (node.text == "+" || node.text == "-" || node.text == "*") &&
               globallyContinuousReal(*node.right);
    }
    return node.type == NodeType::FunctionCall && node.arguments.size() == 1 &&
           (node.text == "sin" || node.text == "cos" || node.text == "exp") &&
           globallyContinuousReal(*node.arguments[0]);
}
std::size_t boundedNodeCount(const AstNode &node, std::size_t cap, std::size_t depth = 0) {
    if (depth > 64)
        return cap + 1;
    std::size_t count = 1;
    auto add = [&](std::size_t n) {
        if (n > cap - std::min(count, cap))
            count = cap + 1;
        else
            count += n;
    };
    if (node.left)
        add(boundedNodeCount(*node.left, cap, depth + 1));
    if (node.right)
        add(boundedNodeCount(*node.right, cap, depth + 1));
    for (const auto &arg : node.arguments)
        add(boundedNodeCount(*arg, cap, depth + 1));
    return count;
}
void substituteVariable(std::unique_ptr<AstNode> &node, const std::string &variable,
                        const AstNode &value) {
    if (node->type == NodeType::Variable && node->text == variable) {
        node = cloneAst(value);
        return;
    }
    if (node->left)
        substituteVariable(node->left, variable, value);
    if (node->right)
        substituteVariable(node->right, variable, value);
    if (node->type == NodeType::FunctionCall && node->arguments.size() >= 2) {
        static const std::set<std::string> binders = {
            "sum",        "sigma",          "limit", "lim",    "diff",    "partial",
            "integrate",  "nintegrate",     "seq",   "recseq", "laplace", "ilaplace",
            "invlaplace", "doubleintegrate"};
        if (binders.count(node->text) && node->arguments[1]->type == NodeType::Variable) {
            const bool shadows = node->arguments[1]->text == variable ||
                                 (node->text == "recseq" && node->arguments.size() >= 3 &&
                                  node->arguments[2]->type == NodeType::Variable &&
                                  node->arguments[2]->text == variable);
            if (!shadows)
                substituteVariable(node->arguments[0], variable, value);
            for (std::size_t i = 2; i < node->arguments.size(); ++i)
                substituteVariable(node->arguments[i], variable, value);
            return;
        }
    }
    for (auto &arg : node->arguments)
        substituteVariable(arg, variable, value);
}
bool resolveSameIndexCalculus(
    std::unique_ptr<AstNode> &node, const std::string &variable,
    const std::function<std::unique_ptr<AstNode>(const AstNode &)> &eval) {
    if (node->type == NodeType::FunctionCall && node->arguments.size() >= 2 &&
        (node->text == "diff" || node->text == "partial" || node->text == "integrate") &&
        node->arguments[1]->type == NodeType::Variable && node->arguments[1]->text == variable) {
        node = eval(*node);
        return true;
    }
    bool changed = false;
    if (node->left)
        changed = resolveSameIndexCalculus(node->left, variable, eval) || changed;
    if (node->right)
        changed = resolveSameIndexCalculus(node->right, variable, eval) || changed;
    for (auto &arg : node->arguments)
        changed = resolveSameIndexCalculus(arg, variable, eval) || changed;
    return changed;
}
bool hasUnsupportedSameIndexBinder(const AstNode &node, const std::string &variable) {
    static const std::set<std::string> binders = {
        "nintegrate", "seq", "recseq", "laplace", "ilaplace", "invlaplace", "doubleintegrate"};
    if (node.type == NodeType::FunctionCall && binders.count(node.text) &&
        node.arguments.size() >= 2 && node.arguments[1]->type == NodeType::Variable &&
        node.arguments[1]->text == variable)
        return true;
    if (node.type == NodeType::FunctionCall && node.text == "doubleintegrate" &&
        node.arguments.size() >= 5 && node.arguments[4]->type == NodeType::Variable &&
        node.arguments[4]->text == variable)
        return true;
    if (node.type == NodeType::FunctionCall && node.text == "recseq" &&
        node.arguments.size() >= 3 && node.arguments[2]->type == NodeType::Variable &&
        node.arguments[2]->text == variable)
        return true;
    if (node.left && hasUnsupportedSameIndexBinder(*node.left, variable))
        return true;
    if (node.right && hasUnsupportedSameIndexBinder(*node.right, variable))
        return true;
    for (const auto &arg : node.arguments)
        if (hasUnsupportedSameIndexBinder(*arg, variable))
            return true;
    return false;
}
struct SumBudgetScope {
    std::size_t &depth;
    std::size_t &remaining;
    SumBudgetScope(std::size_t &depthValue, std::size_t &remainingValue)
        : depth(depthValue), remaining(remainingValue) {
        if (depth == 0)
            remaining = 4096;
        if (depth >= 8)
            throw std::runtime_error("Nested sums exceed the depth limit");
        ++depth;
    }
    ~SumBudgetScope() {
        --depth;
    }
};
bool reservedSummationName(const std::string &name) {
    static const std::set<std::string> reserved = {"i", "j", "pi", "e", "inf", "infinity"};
    return reserved.count(name) != 0;
}
}

CommandEvaluator::CommandEvaluator(AssumptionContext *context, SymbolicBackend *backend)
    : backend_(backend), context_(context ? context : &localContext_) {}

std::unique_ptr<AstNode> CommandEvaluator::normalize(std::unique_ptr<AstNode> node,
                                                     const std::string &variable) const {
    node = simplifyFully(std::move(node));
    node = simplifyRadicals(std::move(node));
    node = simplifyFully(std::move(node));

    if (auto polynomial = astToPolynomial(*node, variable)) {
        return polynomialToAst(*polynomial);
    }

    return refineWithContext(canonicalize(std::move(node)), *context_);
}

std::unique_ptr<AstNode> CommandEvaluator::evaluate(const AstNode &node) const {
    if (node.type == NodeType::FunctionCall)
        return evaluateFunction(node);
    if (node.type == NodeType::UnaryOperation) {
        auto operand = evaluate(*node.left);
        if (dentaku::array::isArray(*operand))
            return node.text == "+"
                       ? std::move(operand)
                       : dentaku::array::negate(
                             *operand, [this](const AstNode &value) { return evaluate(value); });
        return simplifyFully(AstNode::makeUnary(node.text, std::move(operand)));
    }
    if (node.type == NodeType::BinaryOperation) {
        auto left = evaluate(*node.left);
        auto right = evaluate(*node.right);
        if (dentaku::array::isArray(*left) || dentaku::array::isArray(*right)) {
            if (node.text == "/" && !dentaku::array::isArray(*right) &&
                right->type != NodeType::Number &&
                !(right->type == NodeType::Variable &&
                  context_->has(right->text, VariableAssumption::NonZero))) {
                const auto condition = astToString(*right) + " != 0";
                if (std::find(conditions_.begin(), conditions_.end(), condition) ==
                    conditions_.end())
                    conditions_.push_back(condition);
            }
            return dentaku::array::binary(node.text, *left, *right,
                                          [this](const AstNode &value) { return evaluate(value); });
        }
        if (node.text == "/" && astEquals(*left, *right)) {
            bool guaranteedNonZero = false;
            if (right->type == NodeType::Variable)
                guaranteedNonZero = context_->has(right->text, VariableAssumption::NonZero);
            if (!guaranteedNonZero)
                conditions_.push_back(astToString(*right) + " != 0");
            return AstNode::makeInteger(1);
        }
        return normalize(AstNode::makeBinary(node.text, std::move(left), std::move(right)));
    }
    return cloneAst(node);
}

std::unique_ptr<AstNode> CommandEvaluator::evaluateFunction(const AstNode &node) const {
    if (node.text == "sigma" || node.text == "lim") {
        auto canonical = cloneAst(node);
        canonical->text = node.text == "sigma" ? "sum" : "limit";
        return evaluateFunction(*canonical);
    }
    if (node.text == "sum" && node.arguments.size() == 4) {
        const auto variable = variableArgument(node, 1);
        if (reservedSummationName(variable))
            throw std::runtime_error("Summation variable conflicts with a Giac constant");
        SumBudgetScope budget(sumDepth_, remainingSumTerms_);
        auto lower = evaluate(argument(node, 2));
        auto upper = evaluate(argument(node, 3));
        if (lower->type != NodeType::Number || upper->type != NodeType::Number) {
            if (backend_) {
                usedBackend_ = true;
                return backend_->evaluate(node, *context_);
            }
            throw std::runtime_error("Symbolic or infinite sum bounds require Giac");
        }
        auto integerBound = [](const AstNode &bound) -> std::int64_t {
            if (!bound.numberValue.isExact() || !bound.numberValue.rational().isInteger())
                throw std::runtime_error("Summation bounds must be exact integers");
            const auto value = bound.numberValue.rational().numerator();
            return value;
        };
        const auto lo = integerBound(*lower), hi = integerBound(*upper);
        if (hi < lo)
            return AstNode::makeInteger(0);
        const auto span = static_cast<std::uint64_t>(hi) - static_cast<std::uint64_t>(lo);
        if (span >= 4096) {
            throw std::runtime_error("Finite sum exceeds the 4096-term limit");
        }
        if (boundedNodeCount(argument(node, 0), 8192) > 8192) {
            if (backend_) {
                usedBackend_ = true;
                return backend_->evaluate(node, *context_);
            }
            throw std::runtime_error("Summand exceeds the native expression size limit");
        }
        auto summand = cloneAst(argument(node, 0));
        if (hasUnsupportedSameIndexBinder(*summand, variable))
            throw std::runtime_error(
                "This binder cannot safely appear inside a sum using the same variable");
        // A derivative/integral in the same dummy variable does not depend on
        // the iteration value. Prepare it once, then substitute each index.
        resolveSameIndexCalculus(summand, variable,
                                 [this](const AstNode &value) { return evaluate(value); });
        std::unique_ptr<AstNode> total = AstNode::makeInteger(0);
        for (std::int64_t k = lo;; ++k) {
            if (remainingSumTerms_ == 0)
                throw std::runtime_error("Nested finite sums exceed the 4096-term work limit");
            --remainingSumTerms_;
            auto term = cloneAst(*summand);
            auto value = AstNode::makeInteger(k);
            substituteVariable(term, variable, *value);
            term = evaluate(*term);
            if (boundedNodeCount(*term, 8192) > 8192)
                throw std::runtime_error(
                    "Finite sum term exceeds the native expression size limit");
            total = evaluate(*AstNode::makeBinary("+", std::move(total), std::move(term)));
            if (boundedNodeCount(*total, 8192) > 8192)
                throw std::runtime_error("Finite sum exceeds the native expression size limit");
            if (k == hi)
                break;
        }
        return total;
    }
    if (node.text == "sum" && node.arguments.size() != 1)
        throw std::runtime_error("sum() expects values or expression, variable, lower, upper");
    if (node.text == "limit") {
        if (node.arguments.size() != 3 && node.arguments.size() != 4)
            throw std::runtime_error("limit() expects expression, variable, point[, direction]");
        if (reservedSummationName(variableArgument(node, 1)))
            throw std::runtime_error("Limit variable conflicts with a Giac constant");
        if (node.arguments.size() == 4) {
            auto direction = evaluate(argument(node, 3));
            if (direction->type != NodeType::Number || !direction->numberValue.isExact() ||
                !direction->numberValue.rational().isInteger() ||
                direction->numberValue.rational().numerator() < -1 ||
                direction->numberValue.rational().numerator() > 1)
                throw std::runtime_error("Limit direction must be -1, 0, or 1");
        }
        if (!backend_)
            throw std::runtime_error("limit() requires Giac");
        usedBackend_ = true;
        return backend_->evaluate(node, *context_);
    }
    if (dentaku::transforms::handles(node.text)) {
        if (auto result = dentaku::transforms::evaluate(
                node, [this](const AstNode &value) { return evaluate(value); }, conditions_))
            return result;
        if (!backend_)
            throw std::runtime_error(
                "This Laplace transform requires Giac; enable the CAS backend");
        usedBackend_ = true;
        auto result = backend_->evaluate(node, *context_);
        conditions_.push_back(node.text == "laplace"
                                  ? "Valid in the Laplace convergence half-plane"
                                  : node.arguments[2]->text + " >= 0 (causal inverse)");
        return result;
    }
    if (node.text == "nCr" || node.text == "nCn" || node.text == "nPr" || node.text == "nPn") {
        auto canonical = cloneAst(node);
        canonical->text = node.text[1] == 'C' ? "ncr" : "npr";
        return evaluateFunction(*canonical);
    }
    if (node.text == "re" || node.text == "im" || node.text == "conj" || node.text == "arg" ||
        node.text == "mag" || node.text == "rect" || node.text == "polar" ||
        node.text == "parallel") {
        if (node.arguments.size() == 1 &&
            (node.text == "re" || node.text == "im" || node.text == "conj" || node.text == "mag")) {
            auto input = evaluate(argument(node, 0));
            if (dentaku::array::isArray(*input))
                return dentaku::array::evaluate(*input, [&](const AstNode &cell) {
                    std::vector<std::unique_ptr<AstNode>> args;
                    args.push_back(cloneAst(cell));
                    return evaluateFunction(*AstNode::makeFunction(node.text, std::move(args)));
                });
        }
        if (node.text == "polar") {
            if (node.arguments.size() != 1)
                throw std::runtime_error("polar(z) requires one complex value");
            const auto z = evaluateComplexAst(argument(node, 0), {}, AngleMode::Radians);
            if (z == std::complex<double>(0))
                throw std::runtime_error("Phase of zero is undefined");
            std::vector<std::unique_ptr<AstNode>> values;
            values.push_back(AstNode::makeApproximate(std::abs(z)));
            values.push_back(AstNode::makeApproximate(std::arg(z)));
            return AstNode::makeFunction("array", std::move(values));
        }
        auto numeric = cloneAst(node);
        for (auto &arg : numeric->arguments)
            arg = evaluate(*arg);
        const auto z = evaluateComplexAst(*numeric, {}, AngleMode::Radians);
        if (!std::isfinite(z.real()) || !std::isfinite(z.imag()))
            throw std::runtime_error("Nonfinite complex result");
        if (z.imag() == 0)
            return AstNode::makeApproximate(z.real());
        std::vector<std::unique_ptr<AstNode>> values;
        values.push_back(AstNode::makeApproximate(z.real()));
        values.push_back(AstNode::makeApproximate(z.imag()));
        return AstNode::makeFunction("complex", std::move(values));
    }
    if (node.text == "partial" || (node.text == "diff" && node.arguments.size() == 3)) {
        if (node.arguments.size() != 2 && node.arguments.size() != 3)
            throw std::runtime_error("Derivative expects expression, variable[, order]");
        const auto variable = variableArgument(node, 1);
        int order = 1;
        if (node.arguments.size() == 3) {
            auto n = evaluate(argument(node, 2));
            if (n->type != NodeType::Number || !n->numberValue.isExact() ||
                !n->numberValue.rational().isInteger() ||
                n->numberValue.rational().numerator() < 1 ||
                n->numberValue.rational().numerator() > 16)
                throw std::runtime_error("Derivative order must be an integer in 1..16");
            order = int(n->numberValue.rational().numerator());
        }
        auto result = cloneAst(argument(node, 0));
        for (int i = 0; i < order; ++i) {
            std::vector<std::unique_ptr<AstNode>> args;
            args.push_back(std::move(result));
            args.push_back(AstNode::makeVariable(variable));
            result = evaluateFunction(*AstNode::makeFunction("diff", std::move(args)));
        }
        return result;
    }
    if (node.text == "doubleintegrate") {
        if (node.arguments.size() != 3 && node.arguments.size() != 7)
            throw std::runtime_error("doubleintegrate expects (expr,x,y) or (expr,x,a,b,y,c,d)");
        const bool bounded = node.arguments.size() == 7;
        variableArgument(node, 1);
        variableArgument(node, bounded ? 4 : 2);
        std::vector<std::unique_ptr<AstNode>> inner;
        for (std::size_t i = 0; i < (bounded ? 4u : 2u); ++i)
            inner.push_back(cloneAst(argument(node, i)));
        std::vector<std::unique_ptr<AstNode>> outer;
        outer.push_back(AstNode::makeFunction("integrate", std::move(inner)));
        for (std::size_t i = bounded ? 4 : 2; i < node.arguments.size(); ++i)
            outer.push_back(cloneAst(argument(node, i)));
        if (!bounded || backend_)
            return evaluateFunction(*AstNode::makeFunction("integrate", std::move(outer)));
        // Keep the outer variable symbolic while evaluating the inner endpoints.
        // The scalar numerical definite-integral path cannot do that.
        auto integrateBounded = [&](const AstNode &expr, const AstNode &var, const AstNode &lo,
                                    const AstNode &hi) {
            if (!globallyContinuousReal(expr))
                throw std::runtime_error(
                    "Native double integral cannot certify continuity; use Giac");
            std::vector<std::unique_ptr<AstNode>> args;
            args.push_back(cloneAst(expr));
            args.push_back(cloneAst(var));
            auto primitive = evaluateFunction(*AstNode::makeFunction("integrate", std::move(args)));
            auto at = [&](const AstNode &bound) {
                auto value = cloneAst(*primitive);
                auto replace = [&](auto &self, std::unique_ptr<AstNode> &n) -> void {
                    if (n->type == NodeType::Variable && n->text == var.text) {
                        n = cloneAst(bound);
                        return;
                    }
                    if (n->left)
                        self(self, n->left);
                    if (n->right)
                        self(self, n->right);
                    for (auto &a : n->arguments)
                        self(self, a);
                };
                replace(replace, value);
                return value;
            };
            return evaluate(*AstNode::makeBinary("-", at(hi), at(lo)));
        };
        auto first = integrateBounded(argument(node, 0), argument(node, 1), argument(node, 2),
                                      argument(node, 3));
        return integrateBounded(*first, argument(node, 4), argument(node, 5), argument(node, 6));
    }
    if (dentaku::scientific::handles(node.text))
        return dentaku::scientific::evaluate(
            node, [this](const AstNode &value) { return evaluate(value); });
    if (node.text == "solve" && node.arguments.size() == 2 &&
        dentaku::array::isArray(*node.arguments[0]) &&
        dentaku::array::isArray(*node.arguments[1])) {
        if (auto result = dentaku::scientific::linearSystem(*node.arguments[0], *node.arguments[1]))
            return result;
        if (!backend_)
            throw std::runtime_error("Nonlinear or symbolic-coefficient systems require Giac");
    }
    if (node.text == "array" || node.text == "dot" || node.text == "transpose" ||
        node.text == "hadamard" || node.text == "det" || node.text == "determinant")
        return dentaku::array::evaluate(node,
                                        [this](const AstNode &value) { return evaluate(value); });
    if (node.text == "integrate" && node.arguments.size() == 3) {
        const auto variable = variableArgument(node, 1);
        std::vector<std::unique_ptr<AstNode>> args;
        args.push_back(cloneAst(argument(node, 0)));
        args.push_back(cloneAst(argument(node, 1)));
        auto primitive = evaluateFunction(*AstNode::makeFunction("integrate", std::move(args)));
        return normalize(
            AstNode::makeBinary("+", std::move(primitive), evaluate(argument(node, 2))), variable);
    }
    if (node.text == "giac") {
        if (!backend_)
            throw std::runtime_error("Giac backend is not enabled");
        if (node.arguments.size() != 1)
            throw std::runtime_error("giac() expects one expression");
        usedBackend_ = true;
        return backend_->evaluate(*node.arguments[0], *context_);
    }
    // Match the user's original tree before normalization expands powers or
    // rewrites radicals, on both native-only and Giac-enabled builds.
    if (node.text == "integrate" && node.arguments.size() == 2 &&
        argument(node, 1).type == NodeType::Variable) {
        if (backend_ && backend_->handles(node))
            if (auto result =
                    integratePolynomialFunction(argument(node, 0), argument(node, 1).text))
                return result;
        if (auto result = integrateSubstitution(argument(node, 0), argument(node, 1).text))
            return integrateAdvanced(argument(node, 0), argument(node, 1).text);
    }
    if (backend_ && backend_->handles(node)) {
        usedBackend_ = true;
        return backend_->evaluate(node, *context_);
    }
    if (node.text == "commands") {
        if (!node.arguments.empty()) {
            throw std::runtime_error("commands() expects no arguments");
        }

        std::vector<std::unique_ptr<AstNode>> names;

        for (const auto &command : commandCatalog()) {
            const bool alreadyIncluded =
                std::any_of(names.begin(), names.end(),
                            [&](const auto &item) { return item->text == command.name; });

            if (!alreadyIncluded) {
                names.push_back(AstNode::makeVariable(std::string(command.name)));
            }
        }

        return AstNode::makeFunction("set", std::move(names));
    }
    if (node.text == "assume") {
        if (node.arguments.size() != 2)
            throw std::runtime_error("assume(variable, assumption) expects two arguments");
        const auto variable = variableArgument(node, 0);
        const auto &a = argument(node, 1);
        if (a.type != NodeType::Variable)
            throw std::runtime_error("assumption must be a name");
        context_->assume(variable, parseAssumption(a.text));
        return AstNode::makeVariable("ok");
    }
    if (node.text == "forget") {
        if (node.arguments.empty())
            context_->clear();
        else if (node.arguments.size() == 1)
            context_->forget(variableArgument(node, 0));
        else
            throw std::runtime_error("forget() or forget(variable) expected");
        return AstNode::makeVariable("ok");
    }
    if (node.text == "assumptions") {
        if (!node.arguments.empty())
            throw std::runtime_error("assumptions() expects no arguments");
        std::vector<std::unique_ptr<AstNode>> values;
        for (const auto &item : context_->list())
            values.push_back(AstNode::makeVariable(item));
        return AstNode::makeFunction("set", std::move(values));
    }
    if (node.text == "help") {
        if (node.arguments.size() > 1)
            throw std::runtime_error("help() or help(command) expected");
        std::vector<std::unique_ptr<AstNode>> values;
        for (const auto &command : commandCatalog()) {
            if (node.arguments.empty() || (argument(node, 0).type == NodeType::Variable &&
                                           argument(node, 0).text == command.name))
                values.push_back(AstNode::makeVariable(std::string(command.name) + ":" +
                                                       std::string(command.purpose)));
        }
        return AstNode::makeFunction("set", std::move(values));
    }
    if (node.text == "canonical") {
        if (node.arguments.size() != 1) {
            throw std::runtime_error("canonical() expects one argument");
        }

        return canonicalize(evaluate(argument(node, 0)));
    }

    if (node.text == "refine") {
        if (node.arguments.size() != 3) {
            throw std::runtime_error("refine() expects expression, variable, assumption");
        }

        const std::string variable = variableArgument(node, 1);
        const AstNode &assumptionNode = argument(node, 2);

        if (assumptionNode.type != NodeType::Variable) {
            throw std::runtime_error("refine() assumption must be a name");
        }

        return refineWithAssumption(evaluate(argument(node, 0)), variable,
                                    parseAssumption(assumptionNode.text));
    }

    if (node.text == "simplify") {
        if (node.arguments.size() != 1)
            throw std::runtime_error("simplify() expects one argument");
        return normalize(evaluate(argument(node, 0)));
    }
    if (node.text == "expand") {
        if (node.arguments.size() != 1)
            throw std::runtime_error("expand() expects one argument");
        auto expression = evaluate(argument(node, 0));
        return polynomialToAst(requirePolynomial(*expression, "x"));
    }
    if (node.text == "diff") {
        if (node.arguments.size() != 2)
            throw std::runtime_error("diff() expects expression and variable");
        const auto variable = variableArgument(node, 1);
        const auto &raw = argument(node, 0);
        auto expression =
            elementaryDerivativeInput(raw) ? normalize(cloneAst(raw), variable) : evaluate(raw);
        if (auto polynomial = astToPolynomial(*expression, variable))
            return polynomialToAst(polynomial->derivative());
        return normalize(differentiate(*expression, variable), variable);
    }
    if (node.text == "degree") {
        if (node.arguments.size() != 2)
            throw std::runtime_error("degree() expects expression and variable");
        const auto variable = variableArgument(node, 1);
        auto expression = evaluate(argument(node, 0));
        return AstNode::makeInteger(requirePolynomial(*expression, variable).degree());
    }
    if (node.text == "coeff") {
        if (node.arguments.size() != 3)
            throw std::runtime_error("coeff() expects expression, variable, degree");
        const auto variable = variableArgument(node, 1);
        auto expression = evaluate(argument(node, 0));
        auto degreeNode = evaluate(argument(node, 2));
        if (degreeNode->type != NodeType::Number || !degreeNode->numberValue.isExact() ||
            !degreeNode->numberValue.rational().isInteger())
            throw std::runtime_error("Coefficient degree must be an integer");
        return AstNode::makeRational(
            requirePolynomial(*expression, variable)
                .coefficient(static_cast<int>(degreeNode->numberValue.rational().numerator())));
    }
    if (node.text == "approx") {
        if (node.arguments.size() != 1) {
            throw std::runtime_error("approx() expects one argument");
        }

        auto expression = evaluate(argument(node, 0));
        if (dentaku::array::isArray(*expression))
            return dentaku::array::evaluate(*expression, [this](const AstNode &cell) {
                std::vector<std::unique_ptr<AstNode>> args;
                args.push_back(cloneAst(cell));
                return evaluateFunction(*AstNode::makeFunction("approx", std::move(args)));
            });
        const auto value = evaluateComplexAst(*expression, {}, AngleMode::Radians);

        if (!std::isfinite(value.real()) || !std::isfinite(value.imag()))
            throw std::runtime_error("Nonfinite approximate result");
        if (value.imag() == 0) {
            return AstNode::makeApproximate(value.real());
        }

        std::vector<std::unique_ptr<AstNode>> components;
        components.push_back(AstNode::makeApproximate(value.real()));
        components.push_back(AstNode::makeApproximate(value.imag()));

        return AstNode::makeFunction("complex", std::move(components));
    }

    if (node.text == "integrate") {
        if (node.arguments.size() != 2 && node.arguments.size() != 4) {
            throw std::runtime_error("integrate() expects expression, variable, "
                                     "and optionally lower and upper bounds");
        }

        const std::string variable = variableArgument(node, 1);
        auto expression = evaluate(argument(node, 0));

        if (node.arguments.size() == 2) {
            return integrateAdvanced(*expression, variable);
        }

        auto lowerBound = evaluate(argument(node, 2));
        auto upperBound = evaluate(argument(node, 3));

        return evaluateDefiniteIntegral(*expression, variable, *lowerBound, *upperBound);
    }

    if (node.text == "nintegrate") {
        if (node.arguments.size() != 4) {
            throw std::runtime_error("nintegrate() expects expression, variable, lower, upper");
        }
        const std::string variable = variableArgument(node, 1);
        auto expression = evaluate(argument(node, 0));
        const AstNode &lowerNode = argument(node, 2);
        const AstNode &upperNode = argument(node, 3);

        const bool lowerIsNegativeInfinity =
            lowerNode.type == NodeType::UnaryOperation && lowerNode.text == "-" && lowerNode.left &&
            lowerNode.left->type == NodeType::Variable && lowerNode.left->text == "inf";

        const bool upperIsPositiveInfinity =
            upperNode.type == NodeType::Variable && upperNode.text == "inf";

        InfiniteBound lowerType =
            lowerIsNegativeInfinity ? InfiniteBound::NegativeInfinity : InfiniteBound::Finite;

        InfiniteBound upperType =
            upperIsPositiveInfinity ? InfiniteBound::PositiveInfinity : InfiniteBound::Finite;

        double lowerValue = 0.0;
        double upperValue = 0.0;

        if (lowerType == InfiniteBound::Finite) {
            auto lower = evaluate(lowerNode);
            const auto value = evaluateComplexAst(*lower, {}, AngleMode::Radians);
            if (std::abs(value.imag()) > 1e-12) {
                throw std::runtime_error("Complex integration bounds are not supported");
            }
            lowerValue = value.real();
        }

        if (upperType == InfiniteBound::Finite) {
            auto upper = evaluate(upperNode);
            const auto value = evaluateComplexAst(*upper, {}, AngleMode::Radians);
            if (std::abs(value.imag()) > 1e-12) {
                throw std::runtime_error("Complex integration bounds are not supported");
            }
            upperValue = value.real();
        }

        std::complex<double> value;
        try {
            value = improperNumericalIntegral(*expression, variable, lowerType, lowerValue,
                                              upperType, upperValue);
        } catch (const std::exception &error) {
            if (backend_ &&
                std::string(error.what()).find("Unsupported function in complex evaluation:") ==
                    0) {
                usedBackend_ = true;
                return backend_->evaluate(node, *context_);
            }
            throw;
        }
        if (std::abs(value.imag()) < 1e-12)
            return AstNode::makeApproximate(value.real());
        std::vector<std::unique_ptr<AstNode>> parts;
        parts.push_back(AstNode::makeApproximate(value.real()));
        parts.push_back(AstNode::makeApproximate(value.imag()));
        return AstNode::makeFunction("complex", std::move(parts));
    }

    if (node.text == "nroots") {
        if (node.arguments.size() != 2) {
            throw std::runtime_error("nroots() expects expression and variable");
        }

        const auto variable = variableArgument(node, 1);
        auto expression = evaluate(argument(node, 0));
        auto polynomial = requirePolynomial(*expression, variable);

        return numericalRoots(polynomial);
    }
    if (node.text == "quotient" || node.text == "remainder" || node.text == "gcd") {
        if (node.arguments.size() != 3)
            throw std::runtime_error(node.text + "() expects two expressions and a variable");
        const auto variable = variableArgument(node, 2);
        auto left = evaluate(argument(node, 0));
        auto right = evaluate(argument(node, 1));
        auto a = requirePolynomial(*left, variable);
        auto b = requirePolynomial(*right, variable);
        if (node.text == "gcd")
            return polynomialToAst(a.gcd(b));
        auto result = a.divide(b);
        return polynomialToAst(node.text == "quotient" ? result.first : result.second);
    }
    if (node.text == "factor" || node.text == "solve") {
        if (node.arguments.size() != 2)
            throw std::runtime_error(node.text + "() expects expression and variable");
        const auto variable = variableArgument(node, 1);
        std::unique_ptr<AstNode> expression;

        const AstNode &rawExpression = argument(node, 0);

        if (node.text == "solve" && rawExpression.type == NodeType::BinaryOperation &&
            rawExpression.text == "=") {
            expression = AstNode::makeBinary("-", evaluate(*rawExpression.left),
                                             evaluate(*rawExpression.right));
        } else {
            expression = evaluate(rawExpression);
        }

        auto polynomial = requirePolynomial(*expression, variable);
        auto result =
            node.text == "factor" ? factorPolynomial(polynomial) : solvePolynomial(polynomial);

        result = simplifyRadicals(std::move(result));
        return simplifyFully(std::move(result));
    }
    std::vector<std::unique_ptr<AstNode>> arguments;
    for (const auto &value : node.arguments) {
        auto argument = evaluate(*value);
        if (dentaku::array::isArray(*argument))
            throw std::runtime_error("Unsupported array argument to " + node.text + "()");
        arguments.push_back(std::move(argument));
    }
    return normalize(AstNode::makeFunction(node.text, std::move(arguments)));
}
