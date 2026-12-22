#pragma once

#include "../ast.hpp"
#include "../parser.hpp"
#include "../tokenizer.hpp"
#include "../identifier_names.hpp"
#include "../greek_letters.hpp"
#include "../command/command_catalog.hpp"
#include "../symbolic/ast_utils.hpp"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace dentaku::memory {
class NamedMemory {
  public:
    struct Entry {
        std::string name, expression;
    };
    const std::vector<Entry> &entries() const noexcept {
        return entries_;
    }

    void define(std::string oldName, std::string name, std::string expression) {
        oldName = language::canonicalGreekIdentifier(oldName);
        name = language::canonicalGreekIdentifier(name);
        validateName(name);
        if (expression.empty() || expression.size() > 384)
            throw std::invalid_argument("Named memory expression length must be 1..384 bytes");
        auto next = entries_;
        auto parsed = parse(expression, names(next));
        validateReferences(*parsed);
        auto old = oldName.empty() ? next.end() : find(next, oldName);
        if (!oldName.empty() && old == next.end())
            throw std::invalid_argument("Named memory entry does not exist");
        auto dup = find(next, name);
        if (dup != next.end() && dup != old)
            throw std::invalid_argument("Named memory name already exists");
        if (old == next.end()) {
            if (next.size() >= 32)
                throw std::length_error("Named memory is full (32 entries)");
            next.push_back({name, expression});
        } else {
            const std::string prior = old->name;
            old->name = name;
            old->expression = expression;
            if (prior != name)
                for (auto &entry : next)
                    if (entry.name != name) {
                        auto tree = parse(entry.expression, names(next));
                        if (!hasReference(*tree, prior, false))
                            continue;
                        if (renameCapture(*tree, prior, name, {}))
                            throw std::invalid_argument(
                                "Rename would capture a free reference inside a bound expression");
                        renameReferences(*tree, prior, name, false);
                        entry.expression = astToString(*tree);
                        if (entry.expression.size() > 384)
                            throw std::length_error(
                                "Renamed reference exceeds expression length limit");
                    }
        }
        validateAll(next);
        entries_.swap(next);
    }
    void erase(std::string name) {
        name = language::canonicalGreekIdentifier(name);
        auto next = entries_;
        auto it = find(next, name);
        if (it == next.end())
            throw std::invalid_argument("Named memory entry does not exist");
        for (const auto &e : next)
            if (e.name != name) {
                auto tree = parse(e.expression, names(next));
                if (hasReference(*tree, name, false))
                    throw std::invalid_argument(
                        "Cannot delete named memory entry: another entry depends on it");
            }
        next.erase(find(next, name));
        entries_.swap(next);
    }
    std::string snapshot() const {
        std::string out = "DNM1\n" + std::to_string(entries_.size()) + "\n";
        for (const auto &e : entries_)
            out += std::to_string(e.name.size()) + ":" + std::to_string(e.expression.size()) + ":" +
                   e.name + e.expression;
        if (out.size() > 16384)
            throw std::length_error("Named memory snapshot exceeds 16 KiB");
        return out;
    }
    void restore(std::string text) {
        if (text.size() > 16384 || text.compare(0, 5, "DNM1\n") != 0)
            throw std::invalid_argument("Invalid named memory snapshot header/size");
        std::size_t p = 5;
        auto line = text.find('\n', p);
        if (line == std::string::npos)
            throw std::invalid_argument("Invalid named memory count");
        auto count = parseSize(text.substr(p, line - p));
        if (count > 32)
            throw std::invalid_argument("Invalid named memory count");
        p = line + 1;
        std::vector<Entry> next;
        for (std::size_t i = 0; i < count; ++i) {
            auto colon = text.find(':', p);
            if (colon == std::string::npos)
                throw std::invalid_argument("Invalid named memory record");
            auto nl = parseSize(text.substr(p, colon - p));
            p = colon + 1;
            colon = text.find(':', p);
            if (colon == std::string::npos)
                throw std::invalid_argument("Invalid named memory record");
            auto el = parseSize(text.substr(p, colon - p));
            p = colon + 1;
            if (nl > text.size() - p || el > text.size() - p - nl)
                throw std::invalid_argument("Truncated named memory record");
            next.push_back(
                {language::canonicalGreekIdentifier(text.substr(p, nl)), text.substr(p + nl, el)});
            p += nl + el;
        }
        if (p != text.size())
            throw std::invalid_argument("Trailing named memory data");
        validateAll(next);
        entries_.swap(next);
    }
    std::unique_ptr<AstNode> resolve(const AstNode &node,
                                     std::vector<std::string> protectedNames = {}) const {
        std::size_t count = 0;
        return expand(node, protectedNames, {}, count, 1);
    }

  private:
    std::vector<Entry> entries_;
    static std::size_t parseSize(const std::string &s) {
        if (s.empty() || s.size() > 5 ||
            !std::all_of(s.begin(), s.end(), [](char c) { return c >= '0' && c <= '9'; }))
            throw std::invalid_argument("Invalid named memory length");
        return static_cast<std::size_t>(std::stoul(s));
    }
    static std::vector<Entry>::iterator find(std::vector<Entry> &v, const std::string &n) {
        return std::find_if(v.begin(), v.end(), [&](const Entry &e) { return e.name == n; });
    }
    static std::vector<Entry>::const_iterator find(const std::vector<Entry> &v,
                                                   const std::string &n) {
        return std::find_if(v.begin(), v.end(), [&](const Entry &e) { return e.name == n; });
    }
    static std::vector<std::string> names(const std::vector<Entry> &entries) {
        std::vector<std::string> result;
        result.reserve(entries.size());
        for (const auto &entry : entries)
            result.push_back(entry.name);
        return result;
    }
    static std::unique_ptr<AstNode> parse(const std::string &s,
                                          const std::vector<std::string> &known = {}) {
        auto ts = tokenize(s, true, known);
        Parser p(ts);
        auto n = p.parse();
        if (!n)
            throw std::invalid_argument("Invalid named memory expression");
        return n;
    }
    static void validateName(const std::string &n) {
        const auto canonical = language::canonicalGreekIdentifier(n);
        if (n.empty() || n.size() > 24)
            throw std::invalid_argument("Name must contain 1..24 bytes");
        for (std::size_t i = 0; i < n.size();) {
            const auto ch = language::readUtf8(n, i);
            if (!ch.bytes ||
                (!language::isGreekLetter(ch.codepoint) &&
                 !(ch.codepoint < 128 && ((ch.codepoint >= 'A' && ch.codepoint <= 'Z') ||
                                          (ch.codepoint >= 'a' && ch.codepoint <= 'z')))))
                throw std::invalid_argument("Name must contain ASCII or Greek letters");
            i += ch.bytes;
        }
        if (canonical == "i" || canonical == "j" || canonical == "e" || canonical == "pi" ||
            canonical == "inf" || canonical == "Ans")
            throw std::invalid_argument("Name is reserved");
        if (language::isReservedIdentifier(canonical) && canonical != "theta")
            throw std::invalid_argument("Name is a reserved function or command");
    }
    static bool selector(const AstNode &n, std::size_t i) {
        if (n.type != NodeType::FunctionCall)
            return false;
        const auto &f = n.text;
        if (f == "sigma" || (f == "sum" && n.arguments.size() == 4) || f == "limit" || f == "lim")
            return i == 1;
        if (f == "doubleintegrate")
            return i == 1 || (n.arguments.size() == 7 && i == 4);
        if (f == "recseq" || f == "laplace" || f == "ilaplace" || f == "invlaplace" ||
            f == "fourier" || f == "ifourier" || f == "invfourier")
            return i == 1 || i == 2;
        if (f == "diff" || f == "partial" || f == "integrate" || f == "nintegrate" ||
            f == "ndiff" || f == "nsolve" || f == "nroots" || f == "seq" || f == "factor" ||
            f == "solve" || f == "degree" || f == "coeff")
            return i == 1;
        return false;
    }
    static void symbolNames(const AstNode &n, std::vector<std::string> &names) {
        if (n.type == NodeType::Variable)
            names.push_back(n.text);
        if (n.left)
            symbolNames(*n.left, names);
        if (n.right)
            symbolNames(*n.right, names);
        for (const auto &a : n.arguments)
            symbolNames(*a, names);
    }
    static std::vector<std::string> binders(const AstNode &n) {
        std::vector<std::string> b;
        for (std::size_t i = 0; i < n.arguments.size(); ++i)
            if (selector(n, i))
                symbolNames(*n.arguments[i], b);
        return b;
    }
    static bool scopedWalk(const AstNode &n, const std::string &name,
                           std::vector<std::string> bound) {
        if (n.type == NodeType::Variable && n.text == name &&
            std::find(bound.begin(), bound.end(), name) == bound.end())
            return true;
        if (n.left && scopedWalk(*n.left, name, bound))
            return true;
        if (n.right && scopedWalk(*n.right, name, bound))
            return true;
        auto b = binders(n);
        for (std::size_t i = 0; i < n.arguments.size(); ++i) {
            if (selector(n, i))
                continue;
            auto scope = (i == 0 ? bound : bound);
            if (i == 0)
                scope.insert(scope.end(), b.begin(), b.end());
            if (n.text == "doubleintegrate" && n.arguments.size() == 7 && (i == 2 || i == 3) &&
                n.arguments.size() > 4)
                symbolNames(*n.arguments[4], scope);
            if (scopedWalk(*n.arguments[i], name, scope))
                return true;
        }
        return false;
    }
    static bool hasReference(const AstNode &n, const std::string &name, bool) {
        return scopedWalk(n, name, {});
    }
    static bool renameCaptureWalk(const AstNode &n, const std::string &from, const std::string &to,
                                  std::vector<std::string> bound) {
        if (n.type == NodeType::Variable && n.text == from &&
            std::find(bound.begin(), bound.end(), from) == bound.end() &&
            std::find(bound.begin(), bound.end(), to) != bound.end())
            return true;
        if (n.left && renameCaptureWalk(*n.left, from, to, bound))
            return true;
        if (n.right && renameCaptureWalk(*n.right, from, to, bound))
            return true;
        auto b = binders(n);
        for (std::size_t i = 0; i < n.arguments.size(); ++i) {
            if (selector(n, i))
                continue;
            auto scope = bound;
            if (i == 0)
                scope.insert(scope.end(), b.begin(), b.end());
            if (n.text == "doubleintegrate" && n.arguments.size() == 7 && (i == 2 || i == 3) &&
                n.arguments.size() > 4)
                symbolNames(*n.arguments[4], scope);
            if (renameCaptureWalk(*n.arguments[i], from, to, scope))
                return true;
        }
        return false;
    }
    static bool renameCapture(const AstNode &n, const std::string &from, const std::string &to,
                              std::vector<std::string> bound) {
        return renameCaptureWalk(n, from, to, std::move(bound));
    }
    static void renameWalk(AstNode &n, const std::string &from, const std::string &to,
                           std::vector<std::string> bound) {
        if (n.type == NodeType::Variable && n.text == from &&
            std::find(bound.begin(), bound.end(), from) == bound.end())
            n.text = to;
        if (n.left)
            renameWalk(*n.left, from, to, bound);
        if (n.right)
            renameWalk(*n.right, from, to, bound);
        auto b = binders(n);
        for (std::size_t i = 0; i < n.arguments.size(); ++i) {
            if (selector(n, i))
                continue;
            auto scope = bound;
            if (i == 0)
                scope.insert(scope.end(), b.begin(), b.end());
            if (n.text == "doubleintegrate" && n.arguments.size() == 7 && (i == 2 || i == 3) &&
                n.arguments.size() > 4)
                symbolNames(*n.arguments[4], scope);
            renameWalk(*n.arguments[i], from, to, scope);
        }
    }
    static void renameReferences(AstNode &n, const std::string &from, const std::string &to, bool) {
        renameWalk(n, from, to, {});
    }
    static void validateReferences(const AstNode &n) {
        static const std::vector<std::string> forbidden = {
            "assume", "forget", "assumptions", "help", "commands", "giac", "set"};
        if (n.type == NodeType::FunctionCall &&
            std::find(forbidden.begin(), forbidden.end(), n.text) != forbidden.end())
            throw std::invalid_argument("Stateful commands cannot be stored in named memory");
        if (n.left)
            validateReferences(*n.left);
        if (n.right)
            validateReferences(*n.right);
        for (const auto &a : n.arguments)
            validateReferences(*a);
    }
    static void validateAll(const std::vector<Entry> &v) {
        if (v.size() > 32)
            throw std::length_error("Named memory is full");
        std::size_t total = 0;
        for (std::size_t i = 0; i < v.size(); ++i) {
            validateName(v[i].name);
            if (v[i].expression.empty() || v[i].expression.size() > 384)
                throw std::invalid_argument("Invalid named memory expression length");
            for (std::size_t j = 0; j < i; ++j)
                if (v[i].name == v[j].name)
                    throw std::invalid_argument("Duplicate named memory name");
            total += v[i].name.size() + v[i].expression.size();
            auto t = parse(v[i].expression, names(v));
            validateReferences(*t);
        }
        if (total > 16384)
            throw std::length_error("Named memory exceeds 16 KiB");
        NamedMemory m;
        m.entries_ = v;
        for (const auto &e : v) {
            auto t = parse(e.expression, names(v));
            std::size_t count = 0;
            m.expand(*t, {}, {e.name}, count, 1);
        }
    }
    std::unique_ptr<AstNode> expand(const AstNode &n,
                                    const std::vector<std::string> &protectedNames,
                                    std::vector<std::string> stack, std::size_t &count,
                                    std::size_t depth) const {
        if (depth > 64 || ++count > 4096)
            throw std::length_error("Named memory expansion limit exceeded");
        if (n.type == NodeType::Variable && std::find(protectedNames.begin(), protectedNames.end(),
                                                      n.text) == protectedNames.end()) {
            auto it = find(entries_, n.text);
            if (it != entries_.end()) {
                if (std::find(stack.begin(), stack.end(), n.text) != stack.end())
                    throw std::invalid_argument("Cyclic named memory reference");
                stack.push_back(n.text);
                auto t = parse(it->expression, names(entries_));
                return expand(*t, protectedNames, std::move(stack), count, depth + 1);
            }
        }
        auto out = std::make_unique<AstNode>();
        out->type = n.type;
        out->numberValue = n.numberValue;
        out->text = n.text;
        if (n.left)
            out->left = expand(*n.left, protectedNames, stack, count, depth + 1);
        if (n.right)
            out->right = expand(*n.right, protectedNames, stack, count, depth + 1);
        auto binders = protectedNames;
        for (std::size_t i = 0; i < n.arguments.size(); ++i)
            if (selector(n, i))
                symbolNames(*n.arguments[i], binders);
        for (std::size_t i = 0; i < n.arguments.size(); ++i) {
            if (selector(n, i)) {
                out->arguments.push_back(cloneAst(*n.arguments[i]));
                continue;
            }
            auto scope = (i == 0 ? binders : protectedNames);
            if (n.text == "doubleintegrate" && n.arguments.size() == 7 && (i == 2 || i == 3) &&
                n.arguments.size() > 4)
                symbolNames(*n.arguments[4], scope);
            out->arguments.push_back(expand(*n.arguments[i], scope, stack, count, depth + 1));
        }
        return out;
    }
};
}
