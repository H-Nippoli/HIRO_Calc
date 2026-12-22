#include "canonical.hpp"
#include "ast_utils.hpp"
#include "simplify.hpp"
#include <algorithm>
#include <map>
#include <string>
#include <utility>
#include <vector>
namespace {
void collect(std::unique_ptr<AstNode> n, const std::string &op,
             std::vector<std::unique_ptr<AstNode>> &out) {
    if (n->type == NodeType::BinaryOperation && n->text == op) {
        collect(std::move(n->left), op, out);
        collect(std::move(n->right), op, out);
    } else
        out.push_back(std::move(n));
}
std::unique_ptr<AstNode> chain(std::vector<std::unique_ptr<AstNode>> v, const std::string &op) {
    if (v.empty())
        return AstNode::makeInteger(op == "*" ? 1 : 0);
    auto r = std::move(v[0]);
    for (size_t i = 1; i < v.size(); ++i)
        r = AstNode::makeBinary(op, std::move(r), std::move(v[i]));
    return r;
}
bool exactInteger(const AstNode &n, long long &value) {
    if (n.type != NodeType::Number || !n.numberValue.isExact() ||
        n.numberValue.rational().denominator() != 1)
        return false;
    value = n.numberValue.rational().numerator();
    return true;
}
struct Term {
    Rational coefficient{1};
    std::map<std::string, long long> powers;
    std::vector<std::unique_ptr<AstNode>> other;
};
void factorize(std::unique_ptr<AstNode> n, Term &t) {
    if (n->type == NodeType::Number && n->numberValue.isExact()) {
        t.coefficient = t.coefficient * n->numberValue.rational();
        return;
    }
    if (n->type == NodeType::UnaryOperation && n->text == "-") {
        t.coefficient = -t.coefficient;
        factorize(std::move(n->left), t);
        return;
    }
    if (n->type == NodeType::BinaryOperation && n->text == "*") {
        factorize(std::move(n->left), t);
        factorize(std::move(n->right), t);
        return;
    }
    if (n->type == NodeType::Variable) {
        t.powers[n->text]++;
        return;
    }
    if (n->type == NodeType::BinaryOperation && n->text == "^" &&
        n->left->type == NodeType::Variable) {
        long long e;
        if (exactInteger(*n->right, e)) {
            t.powers[n->left->text] += e;
            return;
        }
    }
    t.other.push_back(std::move(n));
}
std::string key(const Term &t) {
    std::string k;
    for (auto &q : t.powers)
        k += q.first + "^" + std::to_string(q.second) + ";";
    for (auto &n : t.other)
        k += astToString(*n) + ";";
    return k;
}
std::unique_ptr<AstNode> build(Term t) {
    std::vector<std::unique_ptr<AstNode>> f;
    if (t.coefficient != Rational(1) || (t.powers.empty() && t.other.empty()))
        f.push_back(AstNode::makeRational(t.coefficient));
    for (auto &q : t.powers) {
        auto v = AstNode::makeVariable(q.first);
        if (q.second != 1)
            v = AstNode::makeBinary("^", std::move(v), AstNode::makeInteger(q.second));
        f.push_back(std::move(v));
    }
    for (auto &n : t.other)
        f.push_back(std::move(n));
    return chain(std::move(f), "*");
}
std::unique_ptr<AstNode> canon(std::unique_ptr<AstNode> n) {
    if (n->left)
        n->left = canon(std::move(n->left));
    if (n->right)
        n->right = canon(std::move(n->right));
    for (auto &a : n->arguments)
        a = canon(std::move(a));
    if (n->type != NodeType::BinaryOperation)
        return n;
    if (n->text == "/") {
        if (n->right->type == NodeType::FunctionCall && n->right->text == "sqrt" &&
            n->right->arguments.size() == 1) {
            auto rad = cloneAst(*n->right->arguments[0]);
            auto num = AstNode::makeBinary("*", std::move(n->left), cloneAst(*n->right));
            return AstNode::makeBinary("/", std::move(num), std::move(rad));
        }
        return n;
    }
    if (n->text == "*") {
        std::vector<std::unique_ptr<AstNode>> v;
        collect(std::move(n), "*", v);
        Term t;
        for (auto &x : v)
            factorize(std::move(x), t);
        return simplifyFully(build(std::move(t)));
    }
    if (n->text == "+") {
        std::vector<std::unique_ptr<AstNode>> v;
        collect(std::move(n), "+", v);
        std::map<std::string, Term> terms;
        for (auto &x : v) {
            Term t;
            factorize(std::move(x), t);
            auto k = key(t);
            if (!terms.count(k)) {
                terms.emplace(k, std::move(t));
            } else
                terms[k].coefficient = terms[k].coefficient + t.coefficient;
        }
        std::vector<std::unique_ptr<AstNode>> out;
        for (auto &q : terms)
            if (q.second.coefficient != Rational(0))
                out.push_back(build(std::move(q.second)));
        std::stable_sort(out.begin(), out.end(), [](const auto &a, const auto &b) {
            bool an = a->type == NodeType::Number, bn = b->type == NodeType::Number;
            if (an != bn)
                return !an;
            return astToString(*a) < astToString(*b);
        });
        return simplifyFully(chain(std::move(out), "+"));
    }
    return n;
}
}
std::unique_ptr<AstNode> canonicalize(std::unique_ptr<AstNode> node) {
    for (int i = 0; i < 8; ++i) {
        auto before = astToString(*node);
        node = canon(std::move(node));
        node = simplifyFully(std::move(node));
        if (astToString(*node) == before)
            break;
    }
    return node;
}
