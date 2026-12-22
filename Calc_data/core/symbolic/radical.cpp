#include "radical.hpp"

#include "ast_utils.hpp"
#include "simplify.hpp"

#include <cstdint>
#include <limits>
#include <stdexcept>
#include <utility>
#include <vector>

namespace {
struct SquareFactor {
    std::int64_t outside = 1;
    std::int64_t inside = 1;
};

SquareFactor extractSquareFactor(std::int64_t value) {
    if (value <= 0) {
        return {1, value};
    }

    SquareFactor result;
    std::int64_t remaining = value;

    for (std::int64_t factor = 2; factor <= remaining / factor; ++factor) {
        std::int64_t count = 0;

        while (remaining % factor == 0) {
            remaining /= factor;
            ++count;
        }

        for (std::int64_t pair = 0; pair < count / 2; ++pair) {
            if (result.outside > std::numeric_limits<std::int64_t>::max() / factor) {
                throw std::overflow_error("Radical simplification overflow");
            }

            result.outside *= factor;
        }

        if (count % 2 != 0) {
            result.inside *= factor;
        }
    }

    result.inside *= remaining;
    return result;
}

std::unique_ptr<AstNode> makeSquareRoot(const Rational &value) {
    std::vector<std::unique_ptr<AstNode>> arguments;
    arguments.push_back(AstNode::makeRational(value));

    return AstNode::makeFunction("sqrt", std::move(arguments));
}

std::unique_ptr<AstNode> simplifyExactSquareRoot(const Rational &value) {
    if (value.isZero()) {
        return AstNode::makeInteger(0);
    }

    if (value < Rational(0)) {
        const Rational positiveValue = -value;
        auto positiveRoot = simplifyExactSquareRoot(positiveValue);

        return simplifyFully(
            AstNode::makeBinary("*", AstNode::makeVariable("i"), std::move(positiveRoot)));
    }

    const SquareFactor numerator = extractSquareFactor(value.numerator());

    const SquareFactor denominator = extractSquareFactor(value.denominator());

    const Rational outside(numerator.outside, denominator.outside);

    const Rational inside(numerator.inside, denominator.inside);

    if (inside.isOne()) {
        return AstNode::makeRational(outside);
    }

    auto radical = makeSquareRoot(inside);

    if (outside.isOne()) {
        return radical;
    }

    return AstNode::makeBinary("*", AstNode::makeRational(outside), std::move(radical));
}

std::unique_ptr<AstNode> simplifyNode(std::unique_ptr<AstNode> node) {
    if (!node) {
        return nullptr;
    }

    if (node->left) {
        node->left = simplifyRadicals(std::move(node->left));
    }

    if (node->right) {
        node->right = simplifyRadicals(std::move(node->right));
    }

    for (auto &argument : node->arguments) {
        argument = simplifyRadicals(std::move(argument));
    }

    const bool isExactSquareRoot = node->type == NodeType::FunctionCall && node->text == "sqrt" &&
                                   node->arguments.size() == 1 &&
                                   node->arguments[0]->type == NodeType::Number &&
                                   node->arguments[0]->numberValue.isExact();

    if (!isExactSquareRoot) {
        return node;
    }

    return simplifyExactSquareRoot(node->arguments[0]->numberValue.rational());
}
}

std::unique_ptr<AstNode> simplifyRadicals(std::unique_ptr<AstNode> node) {
    return simplifyNode(std::move(node));
}
