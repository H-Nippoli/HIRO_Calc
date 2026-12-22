#include "giac_backend.hpp"
#include "core/parser.hpp"
#include "core/tokenizer.hpp"
#include "core/greek_letters.hpp"
#include "core/symbolic/simplify.hpp"
#include "core/symbolic/ast_utils.hpp"
#include "config.h"
#include "gen.h"
#include "global.h"
#include "usual.h"
#include "desolve.h"
#include "intg.h"
#include "lin.h"
#include "series.h"
#include "subst.h"
#include <algorithm>
#include <cctype>
#include <iostream>
#include <set>
#include <sstream>
#include <stdexcept>

namespace {
constexpr const char *manglePrefix = "dentaku_id_";
std::string encodeIdentifier(const std::string &name) {
    if (!dentaku::language::containsGreek(name) && name.rfind(manglePrefix, 0) != 0)
        return name;
    static const char hex[] = "0123456789abcdef";
    std::string out = manglePrefix;
    for (unsigned char byte : name) {
        out.push_back(hex[byte >> 4]);
        out.push_back(hex[byte & 15]);
    }
    return out;
}
bool asciiIdentifierByte(char c) {
    const auto byte = static_cast<unsigned char>(c);
    return std::isalnum(byte) || c == '_';
}
bool validIdentifier(const std::string &name) {
    if (name.empty())
        return false;
    bool first = true;
    for (std::size_t i = 0; i < name.size();) {
        const auto ch = dentaku::language::readUtf8(name, i);
        if (!ch.bytes)
            return false;
        if (ch.codepoint < 128) {
            const auto c = static_cast<unsigned char>(ch.codepoint);
            if (first ? !(std::isalpha(c) || c == '_') : !(std::isalnum(c) || c == '_'))
                return false;
        } else if (!dentaku::language::isGreekLetter(ch.codepoint))
            return false;
        first = false;
        i += ch.bytes;
    }
    return true;
}
std::string decodeIdentifiers(std::string text) {
    for (std::size_t at = 0; (at = text.find(manglePrefix, at)) != std::string::npos;) {
        const auto prefixLength = std::char_traits<char>::length(manglePrefix);
        if (at && asciiIdentifierByte(text[at - 1])) {
            at += prefixLength;
            continue;
        }
        auto end = at + prefixLength;
        while (end < text.size() &&
               ((text[end] >= '0' && text[end] <= '9') || (text[end] >= 'a' && text[end] <= 'f')))
            ++end;
        const auto digits = end - (at + prefixLength);
        if (!digits || digits % 2 || (end < text.size() && asciiIdentifierByte(text[end]))) {
            at = end;
            continue;
        }
        std::string decoded;
        for (std::size_t i = at + prefixLength; i < end; i += 2) {
            auto nibble = [](char c) { return c <= '9' ? c - '0' : c - 'a' + 10; };
            decoded.push_back(static_cast<char>((nibble(text[i]) << 4) | nibble(text[i + 1])));
        }
        if (!validIdentifier(decoded)) {
            at = end;
            continue;
        }
        text.replace(at, end - at, decoded);
        at += decoded.size();
    }
    return text;
}
bool reservedBinderName(const AstNode &node) {
    if (node.type != NodeType::Variable)
        return false;
    static const std::set<std::string> reserved = {"i", "j", "pi", "e", "inf", "infinity"};
    return reserved.count(node.text) != 0;
}
std::size_t nodes(const AstNode &node) {
    std::size_t n = 1;
    if (node.left)
        n += nodes(*node.left);
    if (node.right)
        n += nodes(*node.right);
    for (const auto &a : node.arguments)
        n += nodes(*a);
    return n;
}
std::string serialize(const AstNode &node) {
    if (node.type == NodeType::FunctionCall && node.text == "array") {
        std::string result = "[";
        for (std::size_t i = 0; i < node.arguments.size(); ++i) {
            if (i)
                result += ",";
            result += serialize(*node.arguments[i]);
        }
        return result + "]";
    }
    if (node.type == NodeType::Number)
        return "(" + node.numberValue.toString() + ")";
    if (node.type == NodeType::Variable) {
        if (node.text == "e")
            return "exp(1)";
        if (node.text == "inf")
            return "(+infinity)";
        return encodeIdentifier(node.text);
    }
    if (node.type == NodeType::UnaryOperation)
        return "(" + node.text + serialize(*node.left) + ")";
    if (node.type == NodeType::BinaryOperation)
        return "(" + serialize(*node.left) + node.text + serialize(*node.right) + ")";
    static const std::set<std::string> allowed = {
        "integrate", "sum",      "sigma",     "limit",     "lim",  "diff",       "solve",
        "factor",    "expand",   "simplify",  "canonical", "sin",  "cos",        "tan",
        "asin",      "acos",     "atan",      "sqrt",      "abs",  "ln",         "log",
        "exp",       "erf",      "sinh",      "cosh",      "tanh", "nintegrate", "approx",
        "laplace",   "ilaplace", "invlaplace"};
    if (!allowed.count(node.text))
        throw std::runtime_error("Giac bridge: unsupported function " + node.text);
    std::string name = node.text;
    if (name == "sigma")
        name = "sum";
    if (name == "lim")
        name = "limit";
    if (name == "log")
        name = "log10"; // Dentaku log is base 10; Giac log is natural.
    if (name == "canonical")
        name = "normal";
    if (name == "approx")
        name = "evalf";
    if (name == "nintegrate")
        name = "evalf(integrate";
    std::string result = name + "(";
    for (std::size_t i = 0; i < node.arguments.size(); ++i) {
        if (i)
            result += ",";
        result += serialize(*node.arguments[i]);
    }
    result += ")";
    if (node.text == "nintegrate")
        result += ")";
    return result;
}
void transformResult(std::unique_ptr<AstNode> &node) {
    if (node->left)
        transformResult(node->left);
    if (node->right)
        transformResult(node->right);
    for (auto &arg : node->arguments)
        transformResult(arg);
    if (node->type != NodeType::FunctionCall)
        return;
    static const std::set<std::string> elementary = {"sin",  "cos",  "tan",  "asin", "acos",
                                                     "atan", "exp",  "sqrt", "abs",  "ln",
                                                     "log",  "sinh", "cosh", "tanh"};
    if (!elementary.count(node->text))
        throw std::runtime_error("Unsupported function in transform result: " + node->text);
    if (node->text == "sinh" || node->text == "cosh" || node->text == "tanh") {
        if (node->arguments.size() != 1)
            throw std::runtime_error("Invalid hyperbolic transform result");
        auto exponential = [&](bool negative) {
            std::vector<std::unique_ptr<AstNode>> args;
            auto arg = cloneAst(*node->arguments[0]);
            if (negative)
                arg = AstNode::makeUnary("-", std::move(arg));
            args.push_back(std::move(arg));
            return AstNode::makeFunction("exp", std::move(args));
        };
        const auto name = node->text;
        auto numerator =
            AstNode::makeBinary(name == "cosh" ? "+" : "-", exponential(false), exponential(true));
        auto denominator = name == "tanh"
                               ? AstNode::makeBinary("+", exponential(false), exponential(true))
                               : AstNode::makeInteger(2);
        node = AstNode::makeBinary("/", std::move(numerator), std::move(denominator));
    }
}
// This backend is single-threaded, like CalculatorEngine's assumption session.
struct QuietDiagnostics {
    giac::context *context;
    std::ostringstream stream;
    std::streambuf *coutBuffer;
    std::streambuf *cerrBuffer;
    std::ostream *log;
    explicit QuietDiagnostics(giac::context *c)
        : context(c), coutBuffer(std::cout.rdbuf(stream.rdbuf())),
          cerrBuffer(std::cerr.rdbuf(stream.rdbuf())), log(giac::logptr(c)) {
        giac::logptr(&stream, c);
    }
    ~QuietDiagnostics() {
        giac::logptr(log, context);
        std::cout.rdbuf(coutBuffer);
        std::cerr.rdbuf(cerrBuffer);
    }
};
}
bool GiacBackend::handles(const AstNode &expression) const {
    if (expression.type != NodeType::FunctionCall)
        return false;
    if (expression.text == "sum" || expression.text == "sigma" || expression.text == "limit" ||
        expression.text == "lim" || expression.text == "integrate" || expression.text == "solve" ||
        expression.text == "factor" || expression.text == "laplace" ||
        expression.text == "ilaplace" || expression.text == "invlaplace")
        return true;
    return expression.text == "diff" && nodes(expression) >= 16;
}
std::unique_ptr<AstNode> GiacBackend::evaluate(const AstNode &expression,
                                               const AssumptionContext &assumptions) {
    // Fresh context prevents Giac assignments/assumptions leaking between evaluations.
    giac::context context;
    QuietDiagnostics diagnostics(&context);
    giac::xcas_mode(0, &context);
    giac::angle_radian(true, &context);
    giac::complex_mode(expression.text == "solve", &context);
    const bool transform = expression.text == "laplace" || expression.text == "ilaplace" ||
                           expression.text == "invlaplace";
    const bool limitCommand = expression.text == "limit" || expression.text == "lim";
    const bool sumCommand = expression.text == "sum" || expression.text == "sigma";
    if ((limitCommand || sumCommand) && expression.arguments.size() >= 2 &&
        reservedBinderName(*expression.arguments[1]))
        throw std::runtime_error("Sum/limit variable conflicts with a Giac constant");
    giac::complex_variables(!transform, &context);
    giac::approx_mode(false, &context);
    giac::step_infolevel(&context) = 0;
    std::set<std::string> variables;
    for (const auto &item : assumptions.list())
        variables.insert(item.substr(0, item.find(':')));
    for (const auto &variable : variables) {
        const auto giacVariable = encodeIdentifier(variable);
        std::string constraint;
        if (assumptions.has(variable, VariableAssumption::Integer))
            constraint = giacVariable + ",integer";
        else if (assumptions.has(variable, VariableAssumption::Positive))
            constraint = giacVariable + ">0";
        else if (assumptions.has(variable, VariableAssumption::NonNegative))
            constraint = giacVariable + ">=0";
        else if (assumptions.has(variable, VariableAssumption::Real))
            constraint = giacVariable + ",real";
        else if (assumptions.has(variable, VariableAssumption::NonZero))
            constraint = giacVariable + "!=0";
        // Only a subset is passed when multiple constraints apply; the result remains
        // general rather than silently strengthening the user's assumptions.
        auto assumption =
            giac::eval(giac::gen("assume(" + constraint + ")", &context), 1, &context);
        if (giac::is_undef(assumption))
            throw std::runtime_error("Giac rejected assumption for " + variable);
    }
    giac::gen input;
    if (!limitCommand && !sumCommand) {
        input = giac::gen(serialize(expression), &context);
        if (giac::is_undef(input))
            throw std::runtime_error("Giac parse error");
    }
    giac::gen result;
    int limitDirection = 0;
    if (limitCommand || sumCommand) {
        if ((limitCommand && expression.arguments.size() != 3 &&
             expression.arguments.size() != 4) ||
            (sumCommand && expression.arguments.size() != 4))
            throw std::runtime_error("Invalid Giac sum/limit argument count");
        giac::vecteur args;
        for (const auto &arg : expression.arguments) {
            if (arg->type == NodeType::Variable && (arg->text == "inf" || arg->text == "infinity"))
                args.push_back(giac::plus_inf);
            else if (arg->type == NodeType::UnaryOperation && arg->text == "-" && arg->left &&
                     arg->left->type == NodeType::Variable && arg->left->text == "inf")
                args.push_back(giac::minus_inf);
            else {
                auto value = giac::gen(serialize(*arg), &context);
                if (giac::is_undef(value))
                    throw std::runtime_error("Giac argument parse error");
                args.push_back(giac::eval(value, 1, &context));
            }
        }
        if (limitCommand && args.size() == 4) {
            if (giac::is_one(args[3]))
                limitDirection = 1;
            else if (giac::is_minus_one(args[3]))
                limitDirection = -1;
            else if (!giac::is_zero(args[3]))
                throw std::runtime_error("Limit direction must be -1, 0, or 1");
        }
        const auto sequence = giac::gen(args, giac::_SEQ__VECT);
        result = limitCommand ? giac::_limit(sequence, &context) : giac::_sum(sequence, &context);
    } else if (transform) {
        // The embedded lexer omits some command names. Call the compiled CAS
        // entry point directly, with separately parsed scalar arguments.
        giac::vecteur args;
        for (const auto &arg : expression.arguments)
            args.push_back(giac::eval(giac::gen(serialize(*arg), &context), 1, &context));
        const auto sequence = giac::gen(args, giac::_SEQ__VECT);
        result = expression.text == "laplace" ? giac::_laplace(sequence, &context)
                                              : giac::_ilaplace(sequence, &context);
    } else if (expression.text == "expand" || expression.text == "simplify") {
        if (expression.arguments.size() != 1)
            throw std::runtime_error("CAS command expects one argument");
        const auto value = giac::gen(serialize(*expression.arguments[0]), &context);
        result = expression.text == "expand" ? giac::expand(value, &context)
                                             : giac::_simplify(value, &context);
    } else
        result = giac::eval(input, 1, &context);
    if (giac::is_undef(result))
        throw std::runtime_error("Giac returned undefined");
    if (giac::is_inf(result)) {
        const bool positive = result == giac::plus_inf;
        const bool negative = result == giac::minus_inf;
        if (!limitCommand || (!positive && !negative))
            throw std::runtime_error(
                "Giac returned an unsigned, divergent, or disallowed infinity");
        // GIAC direction 0 computes a two-sided limit and returns infinity only
        // when its left and right behavior agrees. One-sided directions preserve
        // the sign of the limit, not the sign of the approach direction.
        (void)limitDirection;
        return positive ? AstNode::makeVariable("inf")
                        : AstNode::makeUnary("-", AstNode::makeVariable("inf"));
    }
    std::string text = decodeIdentifiers(result.print(&context));
    if (text.size() > 2048)
        throw std::length_error("Giac result exceeds 2048 characters");
    if (text.find("integrate(") != std::string::npos || text.find("int(") != std::string::npos)
        throw std::runtime_error("Giac could not resolve the integral");
    if (expression.text == "laplace" || expression.text == "ilaplace" ||
        expression.text == "invlaplace") {
        if (text.find("laplace(") != std::string::npos ||
            text.find("Dirac(") != std::string::npos ||
            text.find("Heaviside(") != std::string::npos)
            throw std::runtime_error(
                "Unresolved Laplace transform or unsupported distribution result: " + text);
    }
    if (limitCommand &&
        (text.find("limit(") != std::string::npos || text.find("lim(") != std::string::npos))
        throw std::runtime_error("Giac could not resolve the limit");
    if (sumCommand &&
        (text.find("sum(") != std::string::npos || text.find("sigma(") != std::string::npos))
        throw std::runtime_error("Giac could not resolve the sum");
    for (std::size_t pos = 0; (pos = text.find("list[", pos)) != std::string::npos;)
        text.erase(pos, 4);
    std::string normalized;
    for (char c : text) {
        if (c == '[')
            normalized += "set(";
        else if (c == ']')
            normalized += ')';
        else
            normalized += c;
    }
    try {
        auto tokens = tokenize(normalized, true);
        auto ast = Parser(tokens).parse();
        if (transform)
            transformResult(ast);
        return simplifyFully(std::move(ast));
    } catch (const std::exception &) {
        throw std::runtime_error("Giac result cannot be represented by Dentaku AST: " + text);
    }
}
#ifndef ARDUINO
namespace giac {
int lang = 0;
}
const char *paste_clipboard() {
    return "";
}
#endif
