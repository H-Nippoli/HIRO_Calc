#pragma once
#include "core/ast.hpp"
#include "core/complex_evaluator.hpp"
#include "core/parser.hpp"
#include "core/tokenizer.hpp"
#include "core/symbolic/ast_utils.hpp"
#include <algorithm>
#include <cmath>

namespace dentaku::ui {
struct ResultPresentation {
    std::unique_ptr<AstNode> expression;
    bool rounded = false;
};
struct DecimalPresentation {
    std::string text;
    bool rounded = false;
};
inline bool hasDecimalLiteral(const AstNode &source) {
    if (source.type == NodeType::Number && source.numberValue.kind() == NumberKind::DecimalLiteral)
        return true;
    if (source.left && hasDecimalLiteral(*source.left))
        return true;
    if (source.right && hasDecimalLiteral(*source.right))
        return true;
    for (const auto &arg : source.arguments)
        if (hasDecimalLiteral(*arg))
            return true;
    return false;
}
inline bool hasApproximateLiteral(const AstNode &source) {
    if (source.type == NodeType::Number && source.numberValue.kind() == NumberKind::ApproximateReal)
        return true;
    if (source.left && hasApproximateLiteral(*source.left))
        return true;
    if (source.right && hasApproximateLiteral(*source.right))
        return true;
    for (const auto &arg : source.arguments)
        if (hasApproximateLiteral(*arg))
            return true;
    return false;
}
// Divide integers directly so terminating fractions such as 33/5 remain 6.6.
// Normal decimal presentation uses 15 significant digits, half away from zero.
inline DecimalPresentation rationalDecimal(const Rational &value) {
    const auto signedNumerator = value.numerator();
    const auto numerator = signedNumerator < 0 ? std::uint64_t(0) - std::uint64_t(signedNumerator)
                                               : std::uint64_t(signedNumerator);
    const auto denominator = std::uint64_t(value.denominator());
    std::string digits = std::to_string(numerator / denominator);
    std::size_t decimalPoint = digits.size();
    auto remainder = numerator % denominator;
    std::size_t significant = digits == "0" ? 0 : digits.size();
    while (remainder && significant < 16) {
        // Compute remainder*10 / denominator without a 128-bit target type.
        // Both operands stay below denominator (<= INT64_MAX), so their sum
        // fits uint64_t even for the largest supported rational denominator.
        std::uint64_t nextRemainder = 0;
        unsigned quotient = 0;
        for (unsigned addition = 0; addition < 10; ++addition) {
            nextRemainder += remainder;
            if (nextRemainder >= denominator) {
                nextRemainder -= denominator;
                ++quotient;
            }
        }
        const char digit = char('0' + quotient);
        remainder = nextRemainder;
        digits += digit;
        if (significant || digit != '0')
            ++significant;
    }
    const auto first = digits.find_first_not_of('0');
    if (first == std::string::npos)
        return {"0", false};
    const auto end = first + 15;
    bool rounded = remainder != 0;
    if (digits.size() > end) {
        rounded = rounded || digits.find_first_not_of('0', end) != std::string::npos;
        const bool up = digits[end] >= '5';
        digits.resize(end);
        if (up) {
            auto i = digits.size();
            while (i && digits[i - 1] == '9') {
                digits[--i] = '0';
            }
            if (i)
                ++digits[i - 1];
            else {
                digits.insert(digits.begin(), '1');
                ++decimalPoint;
            }
        }
    }
    if (digits.size() < decimalPoint)
        digits.append(decimalPoint - digits.size(), '0');
    if (digits.size() > decimalPoint) {
        digits.insert(decimalPoint, 1, '.');
        while (digits.back() == '0')
            digits.pop_back();
        if (digits.back() == '.')
            digits.pop_back();
    }
    if (signedNumerator < 0)
        digits.insert(digits.begin(), '-');
    return {std::move(digits), rounded};
}
inline ResultPresentation presentResult(const AstNode &source, bool decimal) {
    if (!decimal)
        return {cloneAst(source), false};
    if (source.type == NodeType::Number) {
        if (source.numberValue.isExact() && !source.numberValue.rational().isInteger()) {
            auto value = rationalDecimal(source.numberValue.rational());
            return {AstNode::makeDecimal(std::move(value.text)), value.rounded};
        }
        // Certified decimal strings must never pass through binary64.
        return {cloneAst(source), source.numberValue.kind() == NumberKind::ApproximateReal};
    }
    if (source.type == NodeType::BinaryOperation && source.text == "/" &&
        source.left->type == NodeType::Number && source.right->type == NodeType::Number &&
        source.left->numberValue.isExact() && source.right->numberValue.isExact()) {
        try {
            return presentResult(*AstNode::makeRational(source.left->numberValue.rational() /
                                                        source.right->numberValue.rational()),
                                 true);
        } catch (const std::exception &) {
        } // Fall back to finite numeric presentation.
    }
    // Real constants such as pi/2 and sqrt(2) also have a decimal view.
    // Symbolic expressions, equations and arrays retain their structure.
    if (!hasDecimalLiteral(source) &&
        !(source.type == NodeType::FunctionCall &&
          (source.text == "array" || source.text == "set")) &&
        !(source.type == NodeType::BinaryOperation && source.text == "=")) {
        try {
            const auto value = evaluateComplexAst(source, {}, AngleMode::Radians);
            if (value.imag() == 0 && std::isfinite(value.real()))
                return {AstNode::makeApproximate(value.real()), true};
        } catch (const std::exception &) {
        }
    }
    auto result = std::make_unique<AstNode>();
    result->type = source.type;
    result->text = source.text;
    result->numberValue = source.numberValue;
    bool rounded = false;
    auto append = [&](const AstNode &child) {
        auto item = presentResult(child, true);
        rounded |= item.rounded;
        return std::move(item.expression);
    };
    if (source.left)
        result->left = append(*source.left);
    if (source.right)
        result->right = append(*source.right);
    for (const auto &arg : source.arguments)
        result->arguments.push_back(append(*arg));
    return {std::move(result), rounded};
}
}
