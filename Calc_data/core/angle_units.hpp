#pragma once
#include "evaluator.hpp"
#include "symbolic/ast_utils.hpp"
#include "scientific/transforms.hpp"

// Lower degree expressions once, before symbolic differentiation or numeric
// evaluation. All internal engines then share the same radian AST semantics.
inline std::unique_ptr<AstNode> angleAdjustedAst(const AstNode &input, AngleMode mode) {
    auto result = cloneAst(input);
    if (mode == AngleMode::Radians)
        return result;
    // Transform variables describe time/frequency, not angles in degrees.
    // The conventional transform kernel and its input trigonometry use radians.
    if (input.type == NodeType::FunctionCall && dentaku::transforms::continuous(input.text))
        return result;
    if (input.left)
        result->left = angleAdjustedAst(*input.left, mode);
    if (input.right)
        result->right = angleAdjustedAst(*input.right, mode);
    for (std::size_t i = 0; i < input.arguments.size(); ++i)
        result->arguments[i] = angleAdjustedAst(*input.arguments[i], mode);
    if (input.type != NodeType::FunctionCall)
        return result;
    auto radians = [](std::unique_ptr<AstNode> value) {
        return AstNode::makeBinary(
            "/", AstNode::makeBinary("*", std::move(value), AstNode::makeVariable("pi")),
            AstNode::makeInteger(180));
    };
    auto degrees = [](std::unique_ptr<AstNode> value) {
        return AstNode::makeBinary(
            "/", AstNode::makeBinary("*", std::move(value), AstNode::makeInteger(180)),
            AstNode::makeVariable("pi"));
    };
    if ((input.text == "sin" || input.text == "cos" || input.text == "tan") &&
        input.arguments.size() == 1) {
        const auto &arg = *input.arguments[0];
        // Preserve exact quadrantal values, including a provable zero in CERT32.
        if (arg.type == NodeType::Number && arg.numberValue.isExact() &&
            arg.numberValue.rational().isInteger()) {
            auto n = arg.numberValue.rational().numerator() % 360;
            if (n < 0)
                n += 360;
            if (n % 90 == 0 && input.text != "tan")
                return AstNode::makeInteger(input.text == "sin" ? (n == 90    ? 1
                                                                   : n == 270 ? -1
                                                                              : 0)
                                                                : (n == 0     ? 1
                                                                   : n == 180 ? -1
                                                                              : 0));
            if (input.text == "tan" && n % 180 == 0)
                return AstNode::makeInteger(0);
        }
        result->arguments[0] = radians(std::move(result->arguments[0]));
    } else if (input.text == "arg" && input.arguments.size() == 1) {
        std::vector<std::unique_ptr<AstNode>> args;
        args.push_back(degrees(std::move(result)));
        return AstNode::makeFunction("approx", std::move(args));
    } else if ((input.text == "asin" || input.text == "acos" || input.text == "atan") &&
               input.arguments.size() == 1)
        return degrees(std::move(result));
    else if (input.text == "rect" && input.arguments.size() == 2)
        result->arguments[1] = radians(std::move(result->arguments[1]));
    else if (input.text == "polar" && input.arguments.size() == 1) {
        std::vector<std::unique_ptr<AstNode>> mag, phase, array;
        mag.push_back(cloneAst(*result->arguments[0]));
        phase.push_back(std::move(result->arguments[0]));
        array.push_back(AstNode::makeFunction("mag", std::move(mag)));
        std::vector<std::unique_ptr<AstNode>> phaseDegrees;
        phaseDegrees.push_back(degrees(AstNode::makeFunction("arg", std::move(phase))));
        array.push_back(AstNode::makeFunction("approx", std::move(phaseDegrees)));
        return AstNode::makeFunction("array", std::move(array));
    }
    return result;
}
