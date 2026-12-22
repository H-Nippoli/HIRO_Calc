#pragma once
#include "calculator_shell.hpp"
#include "core/parser.hpp"
#include "core/tokenizer.hpp"
#include "core/symbolic/ast_utils.hpp"
#include <stdexcept>

namespace dentaku::ui {
struct HistoryReferences {
    std::unique_ptr<AstNode> expression;
    std::vector<std::string> conditions;
};
template <class Reader>
inline HistoryReferences resolveHistoryReferences(const AstNode &input, std::size_t count,
                                                  Reader read, bool allowUnits = false) {
    HistoryReferences resolved{cloneAst(input), {}};
    auto resolve = [&](auto &self, std::unique_ptr<AstNode> &node) -> void {
        if (node->type == NodeType::Variable && node->text.size() > 1 && node->text[0] == 'A' &&
            node->text.find_first_not_of("0123456789", 1) == std::string::npos) {
            std::size_t index = 0;
            for (std::size_t i = 1; i < node->text.size(); ++i) {
                if (index > count)
                    throw std::out_of_range("Answer reference outside history");
                index = index * 10 + (node->text[i] - '0');
            }
            if (index == 0 || index > count)
                throw std::out_of_range("Answer reference outside history");
            const auto entry = read(index - 1);
            if (!allowUnits && entry.input.rfind("units: ", 0) == 0)
                throw std::invalid_argument("Use Units app for an answer with units");
            if (!entry.conditions.empty() &&
                std::find(resolved.conditions.begin(), resolved.conditions.end(),
                          entry.conditions) == resolved.conditions.end())
                resolved.conditions.push_back(entry.conditions);
            node = Parser(tokenize(entry.result, true)).parse();
            return; // The stored result is a snapshot, never another history lookup.
        }
        if (node->left)
            self(self, node->left);
        if (node->right)
            self(self, node->right);
        for (auto &arg : node->arguments)
            self(self, arg);
    };
    resolve(resolve, resolved.expression);
    return resolved;
}
inline HistoryReferences resolveHistoryReferences(const AstNode &input,
                                                  const std::deque<HistoryEntry> &history) {
    return resolveHistoryReferences(input, history.size(),
                                    [&](std::size_t i) { return history.at(i); });
}
inline HistoryReferences resolveHistoryReferences(const AstNode &input,
                                                  const CalculatorShell &shell) {
    return resolveHistoryReferences(input, shell.historySize(),
                                    [&](std::size_t i) { return shell.historyEntry(i); });
}
}
