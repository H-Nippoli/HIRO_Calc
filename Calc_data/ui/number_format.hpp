#pragma once
#include "core/ast.hpp"
#include <cctype>
namespace dentaku::ui {
inline void canonicalizeImaginary(AstNode &node, bool engineering) {
    if (!engineering)
        return;
    if (node.type == NodeType::Variable && node.text == "j")
        node.text = "i";
    if (node.left)
        canonicalizeImaginary(*node.left, engineering);
    if (node.right)
        canonicalizeImaginary(*node.right, engineering);
    for (auto &arg : node.arguments)
        canonicalizeImaginary(*arg, engineering);
}
inline std::string displayImaginary(std::string text, bool engineering) {
    if (engineering)
        for (std::size_t i = 0; i < text.size(); ++i)
            if (text[i] == 'i' &&
                (i == 0 || !std::isalnum(static_cast<unsigned char>(text[i - 1]))) &&
                (i + 1 == text.size() || !std::isalnum(static_cast<unsigned char>(text[i + 1]))))
                text[i] = 'j';
    return text;
}
}
