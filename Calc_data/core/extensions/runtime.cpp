#include "runtime.hpp"
#include "../number/modulo.hpp"

#include "../parser.hpp"
#include "../tokenizer.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iomanip>
#include <limits>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace dentaku::extensions {
namespace {
using Array = std::vector<Value>;

std::size_t valueCount(const Value &v, std::size_t depth = 0, std::size_t maxDepth = 24) {
    if (depth > std::min<std::size_t>(maxDepth, 64))
        throw std::length_error("Value nesting limit exceeded");
    if (!v.isArray())
        return 1;
    std::size_t n = 1; // Array containers consume storage too.
    for (const auto &x : v.array()) {
        const auto add = valueCount(x, depth + 1, maxDepth);
        if (add > std::numeric_limits<std::size_t>::max() - n)
            throw std::length_error("Value limit exceeded");
        n += add;
    }
    return n;
}
bool validName(const std::string &s) {
    if (s.empty() || s.size() > 32 || s == "pi" || s == "e")
        return false;
    auto first = static_cast<unsigned char>(s[0]);
    if (!((first >= 'a' && first <= 'z') || (first >= 'A' && first <= 'Z') || first == '_'))
        return false;
    for (unsigned char c : s)
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
              c == '_'))
            return false;
    return true;
}
bool validProgramFile(const std::string &s) {
    if (s.size() <= 5 || s.compare(s.size() - 5, 5, ".json") != 0)
        return false;
    for (std::size_t i = 0; i + 5 < s.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
              c == '_' || c == '-' || c == '+'))
            return false;
    }
    return true;
}
std::string canonicalFilename(std::string s) {
    for (char &c : s)
        if (c >= 'A' && c <= 'Z')
            c = static_cast<char>(c - 'A' + 'a');
    return s;
}
double finite(double x) {
    if (!std::isfinite(x))
        throw std::domain_error("Non-finite numeric result");
    return x;
}

struct Json {
    enum Kind { Object, List, String, Number } kind = Object;
    std::map<std::string, Json> object;
    std::vector<Json> list;
    std::string string;
    double number = 0;
};
class JsonReader {
  public:
    JsonReader(const std::string &text, const Limits &limits) : text_(text), limits_(limits) {
        if (text.size() > limits.maxProgramBytes)
            throw std::length_error("Program JSON byte limit exceeded");
    }
    Json parse() {
        Json v = value(0);
        ws();
        if (pos_ != text_.size())
            fail();
        return v;
    }

  private:
    const std::string &text_;
    const Limits &limits_;
    std::size_t pos_ = 0;
    [[noreturn]] void fail() const {
        throw std::invalid_argument("Invalid program JSON at byte " + std::to_string(pos_));
    }
    void ws() {
        while (pos_ < text_.size() && (text_[pos_] == ' ' || text_[pos_] == '\t' ||
                                       text_[pos_] == '\r' || text_[pos_] == '\n'))
            ++pos_;
    }
    bool take(char c) {
        ws();
        if (pos_ < text_.size() && text_[pos_] == c) {
            ++pos_;
            return true;
        }
        return false;
    }
    void need(char c) {
        if (!take(c))
            fail();
    }
    std::string str(std::size_t max) {
        ws();
        if (pos_ >= text_.size() || text_[pos_++] != '"')
            fail();
        std::string s;
        while (pos_ < text_.size()) {
            unsigned char c = static_cast<unsigned char>(text_[pos_++]);
            if (c == '"')
                return s;
            if (c < 0x20 || c >= 0x80)
                fail();
            if (c == '\\') {
                if (pos_ >= text_.size())
                    fail();
                char e = text_[pos_++];
                if (e == '"' || e == '\\' || e == '/')
                    c = e;
                else
                    fail();
            }
            if (s.size() >= max)
                throw std::length_error("JSON string limit exceeded");
            s += static_cast<char>(c);
        }
        fail();
    }
    Json value(std::size_t depth) {
        if (depth > std::min<std::size_t>(limits_.maxDepth, 56) + 8)
            throw std::length_error("JSON nesting limit exceeded");
        ws();
        if (pos_ >= text_.size())
            fail();
        Json out;
        if (text_[pos_] == '{') {
            ++pos_;
            out.kind = Json::Object;
            if (take('}'))
                return out;
            do {
                auto k = str(32);
                need(':');
                Json v = value(depth + 1);
                if (!out.object.emplace(std::move(k), std::move(v)).second)
                    fail();
            } while (take(','));
            need('}');
            return out;
        }
        if (text_[pos_] == '[') {
            ++pos_;
            out.kind = Json::List;
            if (take(']'))
                return out;
            do {
                if (out.list.size() >= limits_.maxSteps)
                    throw std::length_error("JSON item limit exceeded");
                out.list.push_back(value(depth + 1));
            } while (take(','));
            need(']');
            return out;
        }
        if (text_[pos_] == '"') {
            out.kind = Json::String;
            out.string = str(std::max<std::size_t>(limits_.maxExpressionLength, 128));
            return out;
        }
        auto start = pos_;
        if (text_[pos_] == '-')
            ++pos_;
        if (pos_ >= text_.size() || text_[pos_] < '0' || text_[pos_] > '9')
            fail();
        if (text_[pos_] == '0')
            ++pos_;
        else
            while (pos_ < text_.size() && text_[pos_] >= '0' && text_[pos_] <= '9')
                ++pos_;
        if (pos_ < text_.size() && text_[pos_] == '.') {
            ++pos_;
            auto b = pos_;
            while (pos_ < text_.size() && text_[pos_] >= '0' && text_[pos_] <= '9')
                ++pos_;
            if (b == pos_)
                fail();
        }
        if (pos_ < text_.size() && (text_[pos_] == 'e' || text_[pos_] == 'E')) {
            ++pos_;
            if (pos_ < text_.size() && (text_[pos_] == '+' || text_[pos_] == '-'))
                ++pos_;
            auto b = pos_;
            while (pos_ < text_.size() && text_[pos_] >= '0' && text_[pos_] <= '9')
                ++pos_;
            if (b == pos_)
                fail();
        }
        char *end = nullptr;
        out.kind = Json::Number;
        out.number = std::strtod(text_.substr(start, pos_ - start).c_str(), &end);
        if (!std::isfinite(out.number))
            fail();
        return out;
    }
};
const Json &field(const Json &j, const char *k, Json::Kind kind) {
    if (j.kind != Json::Object)
        throw std::invalid_argument("Expected JSON object");
    auto it = j.object.find(k);
    if (it == j.object.end() || it->second.kind != kind)
        throw std::invalid_argument(std::string("Missing or invalid field: ") + k);
    return it->second;
}
std::string strField(const Json &j, const char *k, std::size_t max) {
    const auto &s = field(j, k, Json::String).string;
    if (s.size() > max)
        throw std::length_error("Field too long");
    return s;
}
void keys(const Json &j, std::initializer_list<const char *> allowed) {
    if (j.kind != Json::Object)
        throw std::invalid_argument("Expected object");
    for (const auto &kv : j.object) {
        bool found = false;
        for (auto k : allowed)
            if (kv.first == k)
                found = true;
        if (!found)
            throw std::invalid_argument("Unknown JSON property: " + kv.first);
    }
}

std::unique_ptr<AstNode> parseAst(const std::string &expr, const Limits &lim) {
    if (expr.empty() || expr.size() > lim.maxExpressionLength)
        throw std::length_error("Expression length limit exceeded");
    auto toks = tokenize(expr, true);
    if (toks.size() > lim.maxExpressionLength + 1)
        throw std::length_error("Expression token limit exceeded");
    Parser p(toks, lim.maxDepth);
    auto ast = p.parse();
    std::size_t nodes = 0;
    std::function<void(const AstNode &, std::size_t)> check = [&](const AstNode &n, std::size_t d) {
        if (d > lim.maxDepth || ++nodes > lim.maxExpressionLength)
            throw std::length_error("Expression AST limit exceeded");
        if (n.type == NodeType::BinaryOperation && n.text != "+" && n.text != "-" &&
            n.text != "*" && n.text != "/" && n.text != "^")
            throw std::invalid_argument("Unsupported operator: " + n.text);
        if (n.left)
            check(*n.left, d + 1);
        if (n.right)
            check(*n.right, d + 1);
        for (const auto &a : n.arguments)
            check(*a, d + 1);
    };
    check(*ast, 0);
    return ast;
}
const std::set<std::string> funcs = {
    "len", "at",   "zeros", "abs",  "sqrt",  "exp",  "ln",  "log", "sin",   "cos",
    "tan", "asin", "acos",  "atan", "floor", "ceil", "pow", "min", "max",   "eq",
    "ne",  "lt",   "le",    "gt",   "ge",    "and",  "or",  "not", "array", "mod"};
void validateFunctions(const AstNode &n) {
    if (n.type == NodeType::FunctionCall && !funcs.count(n.text))
        throw std::invalid_argument("Unknown function: " + n.text);
    if (n.left)
        validateFunctions(*n.left);
    if (n.right)
        validateFunctions(*n.right);
    for (const auto &a : n.arguments)
        validateFunctions(*a);
}

struct Expr {
    std::string source;
    std::shared_ptr<AstNode> ast;
};
Expr compileExpr(std::string source, const Limits &lim) {
    auto ast = parseAst(source, lim);
    validateFunctions(*ast);
    return {std::move(source), std::shared_ptr<AstNode>(std::move(ast))};
}
struct Instruction {
    enum Kind { Set, For, If, While, Return, Assert } kind;
    std::string name, message;
    Expr expr, from, to, step;
    std::vector<Expr> indices;
    std::vector<Instruction> body, alternate;
};
std::vector<Instruction> parseCode(const Json &code, const Limits &lim, std::size_t depth) {
    if (depth > lim.maxDepth)
        throw std::length_error("Program nesting limit exceeded");
    if (code.kind != Json::List)
        throw std::invalid_argument("Expected code array");
    std::vector<Instruction> out;
    out.reserve(code.list.size());
    for (const auto &j : code.list) {
        if (j.kind != Json::Object || j.object.empty())
            throw std::invalid_argument("Invalid instruction shape");
        Instruction x;
        if (j.object.count("set")) {
            keys(j, {"set", "expr", "index"});
            x.kind = Instruction::Set;
            x.name = strField(j, "set", 32);
            if (!validName(x.name))
                throw std::invalid_argument("Invalid variable name");
            x.expr = compileExpr(strField(j, "expr", lim.maxExpressionLength), lim);
            auto ix = j.object.find("index");
            if (ix != j.object.end()) {
                if (ix->second.kind != Json::List || ix->second.list.empty() ||
                    ix->second.list.size() > 2)
                    throw std::invalid_argument("Invalid index list");
                for (const auto &v : ix->second.list) {
                    if (v.kind != Json::String)
                        throw std::invalid_argument("Index expressions must be strings");
                    x.indices.push_back(compileExpr(v.string, lim));
                }
            }
        } else if (j.object.count("for")) {
            keys(j, {"for", "from", "to", "step", "do"});
            x.kind = Instruction::For;
            x.name = strField(j, "for", 32);
            if (!validName(x.name))
                throw std::invalid_argument("Invalid loop variable");
            x.from = compileExpr(strField(j, "from", lim.maxExpressionLength), lim);
            x.to = compileExpr(strField(j, "to", lim.maxExpressionLength), lim);
            auto it = j.object.find("step");
            x.step = compileExpr(
                it == j.object.end() ? "1" : strField(j, "step", lim.maxExpressionLength), lim);
            x.body = parseCode(field(j, "do", Json::List), lim, depth + 1);
        } else if (j.object.count("if")) {
            keys(j, {"if", "then", "else"});
            x.kind = Instruction::If;
            x.expr = compileExpr(strField(j, "if", lim.maxExpressionLength), lim);
            x.body = parseCode(field(j, "then", Json::List), lim, depth + 1);
            auto it = j.object.find("else");
            if (it != j.object.end()) {
                if (it->second.kind != Json::List)
                    throw std::invalid_argument("Expected else array");
                x.alternate = parseCode(it->second, lim, depth + 1);
            }
        } else if (j.object.count("while")) {
            keys(j, {"while", "do"});
            x.kind = Instruction::While;
            x.expr = compileExpr(strField(j, "while", lim.maxExpressionLength), lim);
            x.body = parseCode(field(j, "do", Json::List), lim, depth + 1);
        } else if (j.object.count("return")) {
            keys(j, {"return"});
            x.kind = Instruction::Return;
            x.expr = compileExpr(strField(j, "return", lim.maxExpressionLength), lim);
        } else if (j.object.count("assert")) {
            keys(j, {"assert", "message"});
            x.kind = Instruction::Assert;
            x.expr = compileExpr(strField(j, "assert", lim.maxExpressionLength), lim);
            auto it = j.object.find("message");
            if (it != j.object.end()) {
                if (it->second.kind != Json::String || it->second.string.size() > 128)
                    throw std::invalid_argument("Invalid assertion message");
                x.message = it->second.string;
            }
        } else
            throw std::invalid_argument("Unknown instruction");
        out.push_back(std::move(x));
    }
    return out;
}

struct Exec {
    const Limits &lim;
    std::function<bool()> cancelled;
    std::map<std::string, Value> vars;
    std::size_t steps = 0, ticks = 0;
    void tick() {
        if (++steps > lim.maxSteps)
            throw std::length_error("Execution step limit exceeded");
        if ((++ticks & 63U) == 1U && cancelled && cancelled())
            throw std::runtime_error("Execution cancelled");
    }
    std::size_t storage() const {
        std::size_t n = 0;
        for (const auto &p : vars) {
            auto c = valueCount(p.second, 0, lim.maxDepth);
            if (c > lim.maxValues - n)
                throw std::length_error("Value limit exceeded");
            n += c;
        }
        return n;
    }
    void assign(const std::string &name, Value value) {
        if (!validName(name))
            throw std::invalid_argument("Invalid variable name");
        auto it = vars.find(name);
        const std::size_t used = storage(),
                          old = it == vars.end() ? 0 : valueCount(it->second, 0, lim.maxDepth),
                          added = valueCount(value, 0, lim.maxDepth);
        if (it == vars.end() && vars.size() >= lim.maxVariables)
            throw std::length_error("Variable limit exceeded");
        if (used - old > lim.maxValues || added > lim.maxValues - (used - old))
            throw std::length_error("Value limit exceeded");
        if (it == vars.end())
            vars.emplace(name, std::move(value));
        else
            it->second = std::move(value);
    }
    double scalar(const Value &v) const {
        if (v.isArray())
            throw std::invalid_argument("Expected scalar");
        return v.scalar();
    }
    Value evalNode(const AstNode &n, std::size_t d = 0) {
        tick();
        if (d > lim.maxDepth)
            throw std::length_error("Expression depth limit exceeded");
        if (n.type == NodeType::Number)
            return Value(finite(n.numberValue.toDouble()));
        if (n.type == NodeType::Variable) {
            if (n.text == "pi")
                return Value(3.14159265358979323846);
            if (n.text == "e")
                return Value(2.71828182845904523536);
            auto i = vars.find(n.text);
            if (i == vars.end())
                throw std::invalid_argument("Unknown variable: " + n.text);
            return i->second;
        }
        if (n.type == NodeType::UnaryOperation) {
            auto a = evalNode(*n.left, d + 1);
            double v = scalar(a);
            return Value(finite(n.text == "-" ? -v : v));
        }
        if (n.type == NodeType::BinaryOperation) {
            auto a = evalNode(*n.left, d + 1);
            auto b = evalNode(*n.right, d + 1);
            double x = scalar(a), y = scalar(b), z = 0;
            if (n.text == "+")
                z = x + y;
            else if (n.text == "-")
                z = x - y;
            else if (n.text == "*")
                z = x * y;
            else if (n.text == "/") {
                if (y == 0)
                    throw std::domain_error("Division by zero");
                z = x / y;
            } else {
                if (x == 0 && y < 0)
                    throw std::domain_error("Invalid power domain");
                z = std::pow(x, y);
            }
            return Value(finite(z));
        }
        if (n.type != NodeType::FunctionCall)
            throw std::invalid_argument("Unsupported expression node");
        if (n.text == "array") {
            if (lim.maxValues == 0)
                throw std::length_error("Value limit exceeded");
            Array a;
            std::size_t count = 1;
            for (const auto &arg : n.arguments) {
                a.push_back(evalNode(*arg, d + 1));
                const auto add = valueCount(a.back(), 0, lim.maxDepth);
                if (add > lim.maxValues - count)
                    throw std::length_error("Value limit exceeded");
                count += add;
            }
            return Value(std::move(a));
        }
        if (n.text == "and" || n.text == "or") {
            if (n.arguments.size() != 2)
                throw std::invalid_argument("Invalid argument count for " + n.text);
            const bool lhs = scalar(evalNode(*n.arguments[0], d + 1)) != 0;
            if (n.text == "and" && !lhs)
                return Value(0);
            if (n.text == "or" && lhs)
                return Value(1);
            return Value(scalar(evalNode(*n.arguments[1], d + 1)) != 0 ? 1 : 0);
        }
        if (n.text == "len") {
            if (n.arguments.size() != 1)
                throw std::invalid_argument("Invalid argument count for len");
            if (n.arguments[0]->type == NodeType::Variable) {
                auto it = vars.find(n.arguments[0]->text);
                if (it == vars.end())
                    throw std::invalid_argument("Unknown variable: " + n.arguments[0]->text);
                if (!it->second.isArray())
                    throw std::invalid_argument("len expects an array");
                return Value(double(it->second.array().size()));
            }
            auto v = evalNode(*n.arguments[0], d + 1);
            if (!v.isArray())
                throw std::invalid_argument("len expects an array");
            if (valueCount(v, 0, lim.maxDepth) > lim.maxValues)
                throw std::length_error("Expression temporary value limit exceeded");
            return Value(double(v.array().size()));
        }
        if (n.text == "at") {
            if (n.arguments.size() < 2 || n.arguments.size() > 3)
                throw std::invalid_argument("Invalid argument count for at");
            Value temporary(0);
            const Value *cur = nullptr;
            if (n.arguments[0]->type == NodeType::Variable) {
                auto it = vars.find(n.arguments[0]->text);
                if (it == vars.end())
                    throw std::invalid_argument("Unknown variable: " + n.arguments[0]->text);
                cur = &it->second;
            } else {
                temporary = evalNode(*n.arguments[0], d + 1);
                cur = &temporary;
            }
            for (std::size_t i = 1; i < n.arguments.size(); ++i) {
                double q = scalar(evalNode(*n.arguments[i], d + 1));
                if (!cur->isArray())
                    throw std::invalid_argument("at expects nested arrays");
                if (q < 0 || q != std::floor(q) || q >= cur->array().size())
                    throw std::out_of_range("Array index out of bounds");
                cur = &cur->array()[static_cast<std::size_t>(q)];
            }
            if (cur->isArray() && valueCount(*cur, 0, lim.maxDepth) > lim.maxValues)
                throw std::length_error("Expression temporary value limit exceeded");
            return *cur;
        }
        std::vector<Value> a;
        std::size_t argValues = 0;
        for (const auto &arg : n.arguments) {
            a.push_back(evalNode(*arg, d + 1));
            const auto count = valueCount(a.back(), 0, lim.maxDepth);
            if (count > lim.maxValues - argValues)
                throw std::length_error("Expression temporary value limit exceeded");
            argValues += count;
        }
        auto arity = [&](std::size_t lo, std::size_t hi) {
            if (a.size() < lo || a.size() > hi)
                throw std::invalid_argument("Invalid argument count for " + n.text);
        };
        auto num = [&](std::size_t i) { return scalar(a.at(i)); };
        auto unary = [&](double (*fn)(double), bool positive = false) {
            arity(1, 1);
            double x = num(0);
            if (positive && x < 0)
                throw std::domain_error("Function domain error");
            return Value(finite(fn(x)));
        };
        if (n.text == "zeros") {
            arity(1, 2);
            if (lim.maxValues == 0)
                throw std::length_error("Value limit exceeded");
            double r = num(0), c = a.size() == 2 ? num(1) : 0;
            if (r < 0 || r != std::floor(r) || r > lim.maxValues || c < 0 || c != std::floor(c) ||
                c > lim.maxValues)
                throw std::length_error("Invalid zeros dimensions");
            const auto rr = static_cast<std::size_t>(r), cc = static_cast<std::size_t>(c);
            std::size_t needed;
            if (a.size() == 1) {
                if (rr >= lim.maxValues)
                    throw std::length_error("Value limit exceeded");
                needed = rr + 1;
            } else {
                if (rr && cc > (lim.maxValues - 1) / (rr + 1))
                    throw std::length_error("Value limit exceeded");
                needed = 1 + rr + rr * cc;
                if (needed > lim.maxValues)
                    throw std::length_error("Value limit exceeded");
            }
            if (argValues > lim.maxValues || needed > lim.maxValues - argValues)
                throw std::length_error("Expression temporary value limit exceeded");
            Array rows;
            if (a.size() == 1) {
                rows.resize(rr, Value(0));
            } else {
                for (std::size_t i = 0; i < rr; ++i)
                    rows.emplace_back(Array(cc, Value(0)));
            }
            return Value(std::move(rows));
        }
        if (n.text == "abs")
            return unary(std::fabs);
        if (n.text == "sqrt")
            return unary(std::sqrt, true);
        if (n.text == "exp")
            return unary(std::exp);
        if (n.text == "ln")
            return unary(std::log, true);
        if (n.text == "log")
            return unary(std::log10, true);
        if (n.text == "sin")
            return unary(std::sin);
        if (n.text == "cos")
            return unary(std::cos);
        if (n.text == "tan")
            return unary(std::tan);
        if (n.text == "asin")
            return unary(std::asin);
        if (n.text == "acos")
            return unary(std::acos);
        if (n.text == "atan")
            return unary(std::atan);
        if (n.text == "floor")
            return unary(std::floor);
        if (n.text == "ceil")
            return unary(std::ceil);
        if (n.text == "not") {
            arity(1, 1);
            return Value(num(0) == 0 ? 1 : 0);
        }
        if (n.text == "and" || n.text == "or") {
            arity(2, 2);
            bool x = num(0) != 0, y = num(1) != 0;
            return Value((n.text == "and" ? (x && y) : (x || y)) ? 1 : 0);
        }
        if (n.text == "min" || n.text == "max") {
            arity(1, lim.maxValues);
            double v = num(0);
            for (std::size_t i = 1; i < a.size(); ++i)
                v = n.text == "min" ? std::min(v, num(i)) : std::max(v, num(i));
            return Value(v);
        }
        arity(2, 2);
        double x = num(0), y = num(1);
        if (n.text == "mod")
            return Value(dentaku::number::realModulo(x, y));
        if (n.text == "pow")
            return Value(finite(std::pow(x, y)));
        if (n.text == "eq")
            return Value(x == y ? 1 : 0);
        if (n.text == "ne")
            return Value(x != y ? 1 : 0);
        if (n.text == "lt")
            return Value(x < y ? 1 : 0);
        if (n.text == "le")
            return Value(x <= y ? 1 : 0);
        if (n.text == "gt")
            return Value(x > y ? 1 : 0);
        if (n.text == "ge")
            return Value(x >= y ? 1 : 0);
        throw std::invalid_argument("Unknown function: " + n.text);
    }
    Value eval(const Expr &expr) {
        return evalNode(*expr.ast);
    }
    bool condition(const Expr &e) {
        return scalar(eval(e)) != 0;
    }
    struct Returned {
        bool yes = false;
        Value value{0};
    };
    Returned execute(const std::vector<Instruction> &code, std::size_t d = 0) {
        if (d > lim.maxDepth)
            throw std::length_error("Program depth limit exceeded");
        for (const auto &x : code) {
            tick();
            if (x.kind == Instruction::Set) {
                Value v = eval(x.expr);
                if (x.indices.empty())
                    assign(x.name, std::move(v));
                else {
                    auto it = vars.find(x.name);
                    if (it == vars.end())
                        throw std::invalid_argument("Unknown array variable: " + x.name);
                    const Value *check = &it->second;
                    std::vector<std::size_t> ids;
                    ids.reserve(x.indices.size());
                    for (const auto &ix : x.indices) {
                        double q = scalar(eval(ix));
                        if (q < 0 || q != std::floor(q) || !check->isArray() ||
                            q >= check->array().size())
                            throw std::out_of_range("Array index out of bounds");
                        ids.push_back(static_cast<std::size_t>(q));
                        check = &check->array()[ids.back()];
                    }
                    if (!ids.empty()) {
                        Value *target = &vars.at(x.name);
                        for (std::size_t i = 0; i < ids.size(); ++i)
                            target = &target->array()[ids[i]];
                        const auto used = storage(), old = valueCount(*target, 0, lim.maxDepth),
                                   added = valueCount(v, 0, lim.maxDepth);
                        if (used - old > lim.maxValues || added > lim.maxValues - (used - old))
                            throw std::length_error("Value limit exceeded");
                        *target = std::move(v);
                    }
                }
            } else if (x.kind == Instruction::If) {
                auto r = execute(condition(x.expr) ? x.body : x.alternate, d + 1);
                if (r.yes)
                    return r;
            } else if (x.kind == Instruction::While) {
                while (condition(x.expr)) {
                    tick();
                    auto r = execute(x.body, d + 1);
                    if (r.yes)
                        return r;
                }
            } else if (x.kind == Instruction::For) {
                double from = scalar(eval(x.from)), to = scalar(eval(x.to)),
                       step = scalar(eval(x.step));
                if (step == 0)
                    throw std::domain_error("For step cannot be zero");
                for (double i = from; (step > 0 ? i <= to : i >= to);) {
                    tick();
                    assign(x.name, Value(i));
                    auto r = execute(x.body, d + 1);
                    if (r.yes)
                        return r;
                    double ni = i + step;
                    if (ni == i)
                        throw std::length_error("For loop did not advance");
                    i = finite(ni);
                }
            } else if (x.kind == Instruction::Assert) {
                if (!condition(x.expr))
                    throw std::runtime_error(x.message.empty() ? "Program assertion failed"
                                                               : x.message);
            } else if (x.kind == Instruction::Return) {
                if (x.expr.ast->type == NodeType::Variable) {
                    auto it = vars.find(x.expr.ast->text);
                    if (it != vars.end())
                        return {true, std::move(it->second)};
                }
                return {true, eval(x.expr)};
            }
        }
        return {};
    }
};
} // namespace

struct Program::Impl {
    std::vector<Instruction> code;
};
Value::Value(double v) : scalar_(finite(v)) {}
Value::Value(std::vector<Value> v) : array_(std::move(v)), isArray_(true) {}
bool Value::isArray() const noexcept {
    return isArray_;
}
double Value::scalar() const {
    if (isArray_)
        throw std::invalid_argument("Expected scalar value");
    return scalar_;
}
const std::vector<Value> &Value::array() const {
    if (!isArray_)
        throw std::invalid_argument("Expected array value");
    return array_;
}
std::vector<Value> &Value::array() {
    if (!isArray_)
        throw std::invalid_argument("Expected array value");
    return array_;
}
std::string Value::toString() const {
    if (!isArray_) {
        std::ostringstream o;
        o << std::setprecision(std::numeric_limits<double>::max_digits10) << scalar_;
        return o.str();
    }
    std::string s = "[";
    for (std::size_t i = 0; i < array_.size(); ++i) {
        if (i)
            s += ", ";
        s += array_[i].toString();
    }
    return s + "]";
}
std::unique_ptr<AstNode> Value::toAst() const {
    if (!isArray_)
        return AstNode::makeApproximate(scalar_);
    std::vector<std::unique_ptr<AstNode>> a;
    for (const auto &v : array_)
        a.push_back(v.toAst());
    return AstNode::makeFunction("array", std::move(a));
}
Program::Program() : impl_(std::make_shared<Impl>()) {}
Program::Program(const Program &) = default;
Program &Program::operator=(const Program &) = default;
Program::Program(Program &&) noexcept = default;
Program &Program::operator=(Program &&) noexcept = default;
Program::~Program() = default;
Program parseProgram(const std::string &json, Limits lim) {
    auto root = JsonReader(json, lim).parse();
    keys(root, {"version", "id", "title", "description", "inputs", "code"});
    if (field(root, "version", Json::Number).number != 1)
        throw std::invalid_argument("Unsupported program version");
    Program p;
    p.id = strField(root, "id", 32);
    if (p.id.empty())
        throw std::invalid_argument("Empty program id");
    for (char c : p.id)
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-'))
            throw std::invalid_argument("Invalid program id");
    p.title = strField(root, "title", 32);
    p.description = strField(root, "description", 128);
    const auto &ins = field(root, "inputs", Json::List);
    std::set<std::string> names;
    for (const auto &j : ins.list) {
        keys(j, {"name", "label", "default"});
        Input in{strField(j, "name", 32), strField(j, "label", 64),
                 strField(j, "default", lim.maxExpressionLength)};
        if (!validName(in.name) || !names.insert(in.name).second)
            throw std::invalid_argument("Invalid or duplicate input name");
        auto ast = parseAst(in.defaultExpression, lim);
        validateFunctions(*ast);
        p.inputs.push_back(std::move(in));
        if (p.inputs.size() > lim.maxVariables)
            throw std::length_error("Input count limit exceeded");
    }
    p.impl_->code = parseCode(field(root, "code", Json::List), lim, 0);
    return p;
}
std::vector<CatalogEntry> parseIndex(const std::string &json, Limits lim) {
    auto root = JsonReader(json, lim).parse();
    keys(root, {"version", "apps"});
    if (field(root, "version", Json::Number).number != 1)
        throw std::invalid_argument("Unsupported index version");
    const auto &apps = field(root, "apps", Json::List);
    if (apps.list.size() > 48)
        throw std::length_error("Too many catalog entries");
    std::vector<CatalogEntry> out;
    std::set<std::string> ids, files;
    for (const auto &j : apps.list) {
        keys(j, {"id", "title", "file"});
        CatalogEntry e{strField(j, "id", 32), strField(j, "title", 32), strField(j, "file", 64)};
        if (e.id.empty())
            throw std::invalid_argument("Empty catalog id");
        for (char c : e.id)
            if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-'))
                throw std::invalid_argument("Invalid catalog id");
        if (!validProgramFile(e.file))
            throw std::invalid_argument("Invalid catalog basename; expected ASCII name.json");
        if (!ids.insert(e.id).second || !files.insert(canonicalFilename(e.file)).second)
            throw std::invalid_argument("Duplicate catalog entry");
        out.push_back(std::move(e));
    }
    return out;
}
Value parseValue(const std::string &expression, Limits lim) {
    Exec ex{lim, {}, {}, 0, 0};
    Value v = ex.eval(compileExpr(expression, lim));
    if (valueCount(v, 0, lim.maxDepth) > lim.maxValues)
        throw std::length_error("Value limit exceeded");
    return v;
}
Value run(const Program &p, const std::vector<Value> &args, Limits lim,
          std::function<bool()> cancelled) {
    if (!p.impl_)
        throw std::invalid_argument("Empty program");
    if (args.size() != p.inputs.size())
        throw std::invalid_argument("Incorrect input count");
    if (args.size() > lim.maxVariables)
        throw std::length_error("Variable limit exceeded");
    Exec ex{lim, std::move(cancelled), {}, 0, 0};
    for (std::size_t i = 0; i < args.size(); ++i)
        ex.assign(p.inputs[i].name, args[i]);
    auto r = ex.execute(p.impl_->code);
    if (!r.yes)
        throw std::runtime_error("Program did not return a value");
    if (valueCount(r.value, 0, lim.maxDepth) > lim.maxValues)
        throw std::length_error("Return value limit exceeded");
    return r.value;
}
} // namespace dentaku::extensions
