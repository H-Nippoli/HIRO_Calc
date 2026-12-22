#include "calculator_engine.hpp"

#include "../ast.hpp"
#include "../command/command_evaluator.hpp"
#include "../scientific/scientific_commands.hpp"
#include "../scientific/transforms.hpp"
#include "../parser.hpp"
#include "../symbolic/ast_utils.hpp"
#include "../tokenizer.hpp"
#include "../precision/certified.hpp"
#include "../angle_units.hpp"
#include "../identifier_names.hpp"
#include "../greek_letters.hpp"

#include <algorithm>
#include <exception>
#include <cstring>
#include <stdexcept>
#include <string>
#include <cmath>

namespace {
bool cacheableMath(const AstNode &node) {
    if (node.type == NodeType::FunctionCall) {
        static const char *names[] = {"diff",      "partial",    "doubleintegrate",
                                      "integrate", "nintegrate", "sin",
                                      "cos",       "tan",        "asin",
                                      "acos",      "atan",       "ln",
                                      "log",       "exp",        "sqrt",
                                      "abs",       "erf",        "sinh",
                                      "cosh",      "tanh",       "sigma",
                                      "limit",     "lim"};
        bool known = dentaku::scientific::handles(node.text) ||
                     dentaku::transforms::handles(node.text) || node.text == "array" ||
                     node.text == "complex" || node.text == "approx" || node.text == "solve" ||
                     node.text == "nroots" || node.text == "dot" || node.text == "transpose" ||
                     node.text == "hadamard" || node.text == "det" || node.text == "determinant" ||
                     node.text == "re" || node.text == "im" || node.text == "conj" ||
                     node.text == "arg" || node.text == "mag" || node.text == "rect" ||
                     node.text == "polar" || node.text == "parallel";
        for (const char *name : names)
            known = known || node.text == name;
        if (!known)
            return false;
    }
    if (node.left && !cacheableMath(*node.left))
        return false;
    if (node.right && !cacheableMath(*node.right))
        return false;
    for (const auto &arg : node.arguments)
        if (!cacheableMath(*arg))
            return false;
    return true;
}
void appendCacheKey(const AstNode &node, std::string &key) {
    key += char(node.type);
    key += std::to_string(node.text.size()) + ":" + node.text;
    if (node.type == NodeType::Number) {
        // Decimal text and binary64 payloads can contain identical bytes.
        // Keep their domains separate, including before certified evaluation.
        key += node.numberValue.isExact()                              ? 'E'
               : node.numberValue.kind() == NumberKind::DecimalLiteral ? 'D'
                                                                       : 'A';
        if (node.numberValue.isExact())
            key += node.numberValue.rational().toString();
        else if (node.numberValue.kind() == NumberKind::DecimalLiteral)
            key += node.numberValue.toString();
        else {
            // Printed approximate values may coincide; retain every IEEE-754 bit.
            double value = node.numberValue.toDouble();
            key.append(reinterpret_cast<const char *>(&value), sizeof(value));
        }
    }
    key += '[';
    if (node.left)
        appendCacheKey(*node.left, key);
    key += '|';
    if (node.right)
        appendCacheKey(*node.right, key);
    key += '|';
    for (const auto &arg : node.arguments)
        appendCacheKey(*arg, key);
    key += ']';
}
CalculationResult copyCalculation(const CalculationResult &source, const AstNode *input = nullptr) {
    CalculationResult result;
    result.backend = source.backend;
    result.parsedExpression = source.parsedExpression;
    result.resultExpression = source.resultExpression;
    // The caller already has the input tree. Do not retain a redundant copy
    // in each cache entry; reconstruct it only when returning a cache hit.
    if (input)
        result.parsedAst = cloneAst(*input);
    result.resultAst = cloneAst(*source.resultAst);
    result.resourceUsage = source.resourceUsage;
    result.conditions = source.conditions;
    return result;
}
std::size_t astBytes(const AstNode &node) {
    std::size_t bytes = sizeof(AstNode) + node.text.capacity() + 64 +
                        node.arguments.capacity() * sizeof(std::unique_ptr<AstNode>);
    if (node.numberValue.kind() == NumberKind::DecimalLiteral)
        bytes += node.numberValue.toString().size() + 32;
    if (node.left)
        bytes += astBytes(*node.left);
    if (node.right)
        bytes += astBytes(*node.right);
    for (const auto &arg : node.arguments)
        bytes += astBytes(*arg);
    return bytes;
}
std::size_t calculationBytes(const CalculationResult &result) {
    std::size_t bytes = sizeof(CalculationResult) + result.backend.capacity() +
                        result.parsedExpression.capacity() + result.resultExpression.capacity() +
                        astBytes(*result.resultAst) +
                        result.conditions.capacity() * sizeof(std::string) + 128;
    for (const auto &condition : result.conditions)
        bytes += condition.capacity() + 32;
    return bytes;
}
bool containsPi(const AstNode &node) {
    if (node.type == NodeType::Variable && node.text == "pi")
        return true;
    if (node.left && containsPi(*node.left))
        return true;
    if (node.right && containsPi(*node.right))
        return true;
    for (const auto &arg : node.arguments)
        if (containsPi(*arg))
            return true;
    return false;
}
bool containsFreeVariable(const AstNode &node) {
    if (node.type == NodeType::Variable && node.text != "pi" && node.text != "e" &&
        node.text != "i")
        return true;
    if (node.left && containsFreeVariable(*node.left))
        return true;
    if (node.right && containsFreeVariable(*node.right))
        return true;
    for (const auto &arg : node.arguments)
        if (containsFreeVariable(*arg))
            return true;
    return false;
}
bool safeToApproximate(const AstNode &node) {
    if (node.type == NodeType::FunctionCall) {
        static const char *pureFunctions[] = {"sin",  "cos",     "tan",   "asin",  "acos",
                                              "atan", "ln",      "log",   "exp",   "sqrt",
                                              "abs",  "complex", "array", "approx"};
        bool supported = false;
        for (const char *name : pureFunctions)
            supported = supported || node.text == name;
        if (!supported)
            return false;
    }
    if (node.left && !safeToApproximate(*node.left))
        return false;
    if (node.right && !safeToApproximate(*node.right))
        return false;
    for (const auto &arg : node.arguments)
        if (!safeToApproximate(*arg))
            return false;
    return true;
}
bool finiteNumbers(const AstNode &node) {
    if (node.type == NodeType::Number && !node.numberValue.isExact() &&
        !std::isfinite(node.numberValue.toDouble()))
        return false;
    if (node.left && !finiteNumbers(*node.left))
        return false;
    if (node.right && !finiteNumbers(*node.right))
        return false;
    for (const auto &arg : node.arguments)
        if (!finiteNumbers(*arg))
            return false;
    return true;
}
void replacePiInPlace(std::unique_ptr<AstNode> &node) {
    if (node->type == NodeType::Variable && node->text == "pi") {
        node = AstNode::makeApproximate(std::acos(-1.0));
        return;
    }
    if (node->left)
        replacePiInPlace(node->left);
    if (node->right)
        replacePiInPlace(node->right);
    for (auto &arg : node->arguments)
        replacePiInPlace(arg);
}
struct TreeMeasurement {
    std::size_t nodes = 0;
    std::size_t depth = 0;
};

TreeMeasurement measureTree(const AstNode &node, const EngineLimits &limits, std::size_t &visited,
                            std::size_t currentDepth = 1) {
    if (currentDepth > limits.maxTreeDepth)
        throw std::length_error("AST depth limit exceeded");
    if (++visited > limits.maxNodes) {
        throw std::length_error("AST resource limit exceeded");
    }
    if ((node.type == NodeType::UnaryOperation && !node.left) ||
        (node.type == NodeType::BinaryOperation && (!node.left || !node.right))) {
        throw std::runtime_error("Invalid AST: missing operand");
    }
    TreeMeasurement measurement;
    measurement.nodes = 1;
    measurement.depth = currentDepth;

    const auto includeChild = [&](const AstNode &child) {
        const TreeMeasurement childMeasurement =
            measureTree(child, limits, visited, currentDepth + 1);

        measurement.nodes += childMeasurement.nodes;
        measurement.depth = std::max(measurement.depth, childMeasurement.depth);
    };

    if (node.left) {
        includeChild(*node.left);
    }

    if (node.right) {
        includeChild(*node.right);
    }

    for (const auto &argument : node.arguments) {
        if (!argument)
            throw std::runtime_error("Invalid AST: null argument");
        includeChild(*argument);
    }

    return measurement;
}

std::vector<Token> addImplicitMultiplication(const std::vector<Token> &source,
                                             const std::vector<std::string> &memoryNames) {
    std::vector<Token> result;
    for (const Token &current : source) {
        if (!result.empty() && current.type != TokenType::End) {
            const Token &previous = result.back();
            const bool ends =
                previous.type == TokenType::Number || previous.type == TokenType::Identifier ||
                previous.type == TokenType::RightParen || previous.type == TokenType::RightBracket;
            const bool starts =
                current.type == TokenType::Number || current.type == TokenType::Identifier ||
                current.type == TokenType::LeftParen || current.type == TokenType::LeftBracket;
            const bool call = previous.type == TokenType::Identifier &&
                              current.type == TokenType::LeftParen && previous.text != "pi" &&
                              previous.text != "theta" &&
                              !dentaku::language::containsGreek(previous.text) &&
                              !dentaku::language::isMemoryName(previous.text, memoryNames);
            if (ends && starts && !call)
                result.push_back({TokenType::Operator, "*", current.position});
        }
        result.push_back(current);
    }
    return result;
}

bool hasPiCall(const AstNode &node) {
    if (node.type == NodeType::FunctionCall && node.text == "pi")
        return true;
    if (node.left && hasPiCall(*node.left))
        return true;
    if (node.right && hasPiCall(*node.right))
        return true;
    for (const auto &arg : node.arguments)
        if (hasPiCall(*arg))
            return true;
    return false;
}
void normalizePiCallsInPlace(std::unique_ptr<AstNode> &node) {
    if (node->type == NodeType::FunctionCall && node->text == "pi") {
        if (node->arguments.size() != 1)
            throw std::invalid_argument("Invalid pi function arity");
        auto coefficient = std::move(node->arguments.front());
        node = AstNode::makeBinary("*", AstNode::makeVariable("pi"), std::move(coefficient));
    }
    if (node->left)
        normalizePiCallsInPlace(node->left);
    if (node->right)
        normalizePiCallsInPlace(node->right);
    for (auto &arg : node->arguments)
        normalizePiCallsInPlace(arg);
}

ErrorCode classifyError(const std::string &message) {
    if (message.find("depth limit") != std::string::npos)
        return ErrorCode::RecursionLimit;
    if (message.find("resource limit") != std::string::npos)
        return ErrorCode::ExpressionTooLarge;
    if (message.find("dimensions") != std::string::npos ||
        message.find("Matrix rows") != std::string::npos ||
        message.find("Array cannot mix") != std::string::npos)
        return ErrorCode::DomainError;
    if (message.find("Division by zero") != std::string::npos ||
        message.find("division by zero") != std::string::npos) {
        return ErrorCode::DivisionByZero;
    }

    if (message.find("overflow") != std::string::npos) {
        return ErrorCode::IntegerOverflow;
    }

    if (message.find("polynomial") != std::string::npos) {
        return ErrorCode::NotPolynomial;
    }

    if (message.find("converge") != std::string::npos) {
        return ErrorCode::NumericalFailure;
    }

    if (message.find("Unexpected") != std::string::npos ||
        message.find("Expected") != std::string::npos ||
        message.find("Invalid") != std::string::npos) {
        return ErrorCode::SyntaxError;
    }

    if (message.find("Unsupported") != std::string::npos ||
        message.find("cannot integrate") != std::string::npos) {
        return ErrorCode::UnsupportedExpression;
    }

    return ErrorCode::InternalError;
}
}

CalculatorEngine::CalculatorEngine(EngineLimits limits, SymbolicBackend *backend)
    : limits_(limits), backend_(backend) {}

Result<CalculationResult> CalculatorEngine::execute(std::string_view input) const noexcept {
    try {
        if (input.size() > limits_.maxInputLength) {
            return Result<CalculationResult>::failure(ErrorCode::ExpressionTooLarge,
                                                      "Input exceeds the configured length limit");
        }

        const std::string inputText(input);
        std::vector<std::string> namedMemoryNames;
        namedMemoryNames.reserve(namedMemory_.entries().size());
        for (const auto &entry : namedMemory_.entries())
            namedMemoryNames.push_back(entry.name);
        const auto tokens = addImplicitMultiplication(tokenize(inputText, false, namedMemoryNames),
                                                      namedMemoryNames);

        const std::size_t tokenCount = tokens.empty() ? 0 : tokens.size() - 1;

        if (tokenCount > limits_.maxTokens) {
            return Result<CalculationResult>::failure(ErrorCode::ExpressionTooLarge,
                                                      "Token count exceeds the configured limit");
        }

        Parser parser(tokens);
        auto parsed = parser.parse();
        auto result = executeAst(*parsed);
        if (result) {
            result.value().resourceUsage.inputLength = input.size();
            result.value().resourceUsage.tokenCount = tokenCount;
        }
        return result;
    } catch (const std::exception &exception) {
        return Result<CalculationResult>::failure(classifyError(exception.what()),
                                                  exception.what());
    } catch (...) {
        return Result<CalculationResult>::failure(ErrorCode::InternalError,
                                                  "Unknown calculator engine failure");
    }
}

Result<CalculationResult> CalculatorEngine::executeAst(const AstNode &input) const noexcept {
    try {
        std::size_t visited = 0;
        const TreeMeasurement inputTree = measureTree(input, limits_, visited);

        if (inputTree.nodes > limits_.maxNodes) {
            return Result<CalculationResult>::failure(
                ErrorCode::ExpressionTooLarge, "Input AST exceeds the configured node limit");
        }

        if (inputTree.depth > limits_.maxTreeDepth) {
            return Result<CalculationResult>::failure(
                ErrorCode::RecursionLimit, "Input AST exceeds the configured depth limit");
        }

        std::unique_ptr<AstNode> expandedOwned;
        const AstNode *expandedInput = &input;
        TreeMeasurement expandedTree = inputTree;
        if (!namedMemory_.entries().empty()) {
            expandedOwned = namedMemory_.resolve(input);
            expandedInput = expandedOwned.get();
            visited = 0;
            expandedTree = measureTree(*expandedInput, limits_, visited);
            if (expandedTree.nodes > limits_.maxNodes || expandedTree.depth > limits_.maxTreeDepth)
                return Result<CalculationResult>::failure(
                    ErrorCode::ExpressionTooLarge,
                    "Expanded named memory exceeds the configured AST limits");
        }

        if (hasPiCall(*expandedInput)) {
            if (!expandedOwned)
                expandedOwned = cloneAst(*expandedInput);
            normalizePiCallsInPlace(expandedOwned);
            expandedInput = expandedOwned.get();
            visited = 0;
            expandedTree = measureTree(*expandedInput, limits_, visited);
            if (expandedTree.nodes > limits_.maxNodes || expandedTree.depth > limits_.maxTreeDepth)
                return Result<CalculationResult>::failure(
                    ErrorCode::ExpressionTooLarge,
                    "Normalized pi expression exceeds the configured AST limits");
        }

        bool eligible =
            expandedInput->type == NodeType::FunctionCall && cacheableMath(*expandedInput);
        std::string cacheKey;
        if (!eligible)
            clearResultCache(); // Includes all assumption/session-changing commands, even nested.
        else if (cacheEntries_ && cacheBudget_) {
            cacheKey = certifiedMode_ ? "C" + std::to_string(certifiedDigits_) : "N";
            cacheKey += piMode_ == PiMode::Numeric ? "P1" : "P0";
            cacheKey += angleMode_ == AngleMode::Degrees ? "D" : "R";
            appendCacheKey(*expandedInput, cacheKey);
            for (auto entry = resultCache_.rbegin(); entry != resultCache_.rend(); ++entry)
                if (entry->key == cacheKey) {
                    auto result = copyCalculation(entry->value, &input);
                    result.parsedExpression = astToString(input);
                    result.cacheHit = true;
                    resultCache_.splice(resultCache_.end(), resultCache_, std::prev(entry.base()));
                    return Result<CalculationResult>::success(std::move(result));
                }
        }

        CommandEvaluator evaluator(&assumptions_, backend_);
        auto adjusted = angleMode_ == AngleMode::Degrees
                            ? angleAdjustedAst(*expandedInput, angleMode_)
                            : nullptr;
        const auto &angleEffective = adjusted ? *adjusted : *expandedInput;
        std::unique_ptr<AstNode> numericInput;
        const bool numericPi = piMode_ == PiMode::Numeric && !certifiedMode_;
        if (numericPi && containsPi(angleEffective)) {
            numericInput = cloneAst(angleEffective);
            replacePiInPlace(numericInput);
        }
        const AstNode &effective = numericInput ? *numericInput : angleEffective;
        if (adjusted) {
            visited = 0;
            measureTree(effective, limits_, visited);
        }
        auto resultNode = certifiedMode_ ? dentaku::precision::evaluate(effective, certifiedDigits_)
                                         : evaluator.evaluate(effective);
        if (numericPi) {
            // Validate backend output before the recursive pi/constant visitors.
            visited = 0;
            measureTree(*resultNode, limits_, visited);
        }
        const bool resultHasPi = numericPi && containsPi(*resultNode);
        if (numericInput || resultHasPi) {
            if (resultHasPi)
                replacePiInPlace(resultNode);
            if (safeToApproximate(*resultNode) && !containsFreeVariable(*resultNode)) {
                std::vector<std::unique_ptr<AstNode>> arguments;
                arguments.push_back(std::move(resultNode));
                auto request = AstNode::makeFunction("approx", std::move(arguments));
                try {
                    auto evaluated = evaluator.evaluate(*request);
                    if (finiteNumbers(*evaluated) && !containsFreeVariable(*evaluated))
                        resultNode = std::move(evaluated);
                    else
                        resultNode = std::move(request->arguments.front());
                } catch (...) {
                    // Keep a finite pi approximation when the expression is unsupported.
                    resultNode = std::move(request->arguments.front());
                }
            }
        }
        visited = 0;
        const TreeMeasurement outputTree = measureTree(*resultNode, limits_, visited);

        if (outputTree.nodes > limits_.maxNodes || outputTree.depth > limits_.maxTreeDepth) {
            return Result<CalculationResult>::failure(
                ErrorCode::ExpressionTooLarge, "Result AST exceeds the configured node limit");
        }

        CalculationResult result;
        result.backend = certifiedMode_ ? "certified-" + std::to_string(certifiedDigits_)
                         : evaluator.usedBackend() && backend_ ? backend_->name()
                                                               : "native";
        result.parsedExpression = astToString(input);
        result.resultExpression = astToString(*resultNode);
        result.parsedAst = cloneAst(input);
        result.resultAst = std::move(resultNode);
        result.conditions = evaluator.conditions();
        result.resourceUsage.inputLength = 0;
        result.resourceUsage.tokenCount = 0;
        result.resourceUsage.inputNodeCount = expandedTree.nodes;
        result.resourceUsage.outputNodeCount = outputTree.nodes;
        result.resourceUsage.maximumTreeDepth = std::max(expandedTree.depth, outputTree.depth);

        if (result.resultExpression.size() > limits_.maxOutputLength) {
            return Result<CalculationResult>::failure(
                ErrorCode::ExpressionTooLarge,
                "Formatted result exceeds the configured output limit");
        }

        if (!cacheKey.empty()) {
            auto bytes = calculationBytes(result) + cacheKey.capacity() + 128;
            if (bytes <= cacheBudget_) {
                try {
                    while (!resultCache_.empty() && (resultCache_.size() >= cacheEntries_ ||
                                                     cachedBytes_ > cacheBudget_ - bytes)) {
                        cachedBytes_ -= resultCache_.front().bytes;
                        resultCache_.pop_front();
                    }
                    resultCache_.push_back({std::move(cacheKey), copyCalculation(result), bytes});
                    cachedBytes_ += bytes;
                } catch (const std::bad_alloc &) {
                    clearResultCache(); // A valid answer must not fail only because caching ran out of memory.
                }
            }
        }

        return Result<CalculationResult>::success(std::move(result));
    } catch (const std::exception &exception) {
        return Result<CalculationResult>::failure(classifyError(exception.what()),
                                                  exception.what());
    } catch (...) {
        return Result<CalculationResult>::failure(ErrorCode::InternalError,
                                                  "Unknown calculator engine failure");
    }
}

const EngineLimits &CalculatorEngine::limits() const noexcept {
    return limits_;
}
void CalculatorEngine::setLimits(EngineLimits limits) noexcept {
    clearResultCache();
    limits_ = limits;
}

void CalculatorEngine::resetSession() noexcept {
    assumptions_.clear();
    clearResultCache();
}

void CalculatorEngine::setBackend(SymbolicBackend *backend) noexcept {
    backend_ = backend;
    clearResultCache();
}
void CalculatorEngine::configureResultCache(std::size_t entries, std::size_t bytes) noexcept {
    clearResultCache();
    cacheEntries_ = entries;
    cacheBudget_ = bytes;
}
void CalculatorEngine::clearResultCache() const noexcept {
    resultCache_.clear();
    cachedBytes_ = 0;
}

void CalculatorEngine::setCertifiedMode(bool enabled) noexcept {
    if (certifiedMode_ == enabled)
        return;
    certifiedMode_ = enabled;
    clearResultCache();
}
void CalculatorEngine::setAngleMode(AngleMode mode) noexcept {
    if (angleMode_ == mode)
        return;
    angleMode_ = mode;
    clearResultCache();
}
void CalculatorEngine::setPiMode(PiMode mode) noexcept {
    if (piMode_ == mode)
        return;
    piMode_ = mode;
    clearResultCache();
}

void CalculatorEngine::setNamedMemory(dentaku::memory::NamedMemory memory) noexcept {
    namedMemory_ = std::move(memory);
    clearResultCache();
}

void CalculatorEngine::setCertifiedDigits(unsigned digits) {
    if (digits != 32 && digits != 48)
        throw std::invalid_argument("Certified digits must be 32 or 48");
    if (certifiedDigits_ == digits)
        return;
    certifiedDigits_ = digits;
    clearResultCache();
}
