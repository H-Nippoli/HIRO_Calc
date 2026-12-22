#include "calculation_workspace.hpp"
#include "../parser.hpp"
#include "../tokenizer.hpp"
#include "../complex_evaluator.hpp"
#include "../symbolic/ast_utils.hpp"
#include "../angle_units.hpp"
#include "../command/command_catalog.hpp"
#include "../greek_letters.hpp"
#include <algorithm>
#include <unordered_map>
#include <cmath>
#include <stdexcept>
namespace dentaku::workspace {
namespace {
bool constantName(const std::string &s) {
    return s == "i" || s == "j" || s == "pi" || s == "e" || s == "inf" ||
           (s.size() > 1 && s[0] == 'A' &&
            s.find_first_not_of("0123456789", 1) == std::string::npos);
}
std::vector<std::size_t> selectors(const AstNode &n) {
    if (n.type != NodeType::FunctionCall)
        return {};
    const auto &f = n.text;
    if (f == "doubleintegrate")
        return {1, n.arguments.size() == 7 ? 4u : 2u};
    if (f == "recseq")
        return {1, 2};
    if (f == "sigma" || (f == "sum" && n.arguments.size() == 4) || f == "limit" || f == "lim")
        return {1};
    if (f == "laplace" || f == "ilaplace" || f == "invlaplace" || f == "fourier" ||
        f == "ifourier" || f == "invfourier")
        return {1, 2};
    if (f == "diff" || f == "partial" || f == "integrate" || f == "nintegrate" || f == "ndiff" ||
        f == "nsolve" || f == "nroots" || f == "seq" || f == "factor" || f == "solve" ||
        f == "degree" || f == "coeff")
        return {1};
    return {};
}
void symbolNames(const AstNode &n, std::vector<std::string> &names) {
    if (n.type == NodeType::Variable)
        names.push_back(n.text);
    for (const auto &a : n.arguments)
        symbolNames(*a, names);
}
void checkTree(const AstNode &n, const EngineLimits &limits, std::size_t &count,
               std::size_t depth = 1) {
    if (++count > limits.maxNodes || depth > limits.maxTreeDepth)
        throw std::length_error("Workspace AST resource/depth limit exceeded");
    if (n.left)
        checkTree(*n.left, limits, count, depth + 1);
    if (n.right)
        checkTree(*n.right, limits, count, depth + 1);
    for (const auto &a : n.arguments)
        checkTree(*a, limits, count, depth + 1);
}
}
MemoryBudget MemoryBudget::fromFree(std::size_t internal, std::size_t external, bool p4) {
    MemoryBudget b;
    // Free memory is assigned to real expression/parameter work, never pre-filled.
    if (internal < 24 * 1024 || external < 768 * 1024)
        return b;
    b.usableBytes = external - 512 * 1024;
    b.variables = std::min<std::size_t>(p4 ? 2048 : 512, b.usableBytes / 2048);
    b.limits.maxNodes = std::min<std::size_t>(p4 ? 8192 : 2048, b.usableBytes / 2048);
    b.limits.maxInputLength = std::min<std::size_t>(p4 ? 16384 : 8192, b.limits.maxNodes * 4);
    b.limits.maxTokens = b.limits.maxNodes * 2;
    b.limits.maxTreeDepth = p4 ? 64 : 48;
    b.limits.maxOutputLength = p4 ? 32768 : 16384;
    return b;
}
bool CalculationWorkspace::allowedName(const std::string &name) {
    const auto canonical = language::canonicalGreekIdentifier(name);
    if (name.empty() || name.size() > 24 || constantName(canonical))
        return false;
    for (const auto &command : commandCatalog())
        if (canonical == command.name)
            return false;
    for (const auto *reserved :
         {"sin",     "cos", "tan",  "asin",     "acos",        "atan",    "sqrt",   "exp",   "ln",
          "log",     "abs", "sinh", "cosh",     "tanh",        "erf",     "erfc",   "array", "giac",
          "complex", "set", "real", "positive", "nonnegative", "nonzero", "integer"})
        if (canonical == reserved)
            return false;
    for (std::size_t i = 0; i < name.size();) {
        const auto ch = language::readUtf8(name, i);
        if (!ch.bytes)
            return false;
        if (ch.codepoint < 128) {
            const char c = static_cast<char>(ch.codepoint);
            if (!(i ? ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                       c == '_')
                    : ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_')))
                return false;
        } else if (!language::isGreekLetter(ch.codepoint))
            return false;
        i += ch.bytes;
    }
    return true;
}
void CalculationWorkspace::configure(std::size_t maximum) {
    maximum_ = std::max(maximum, parameters_.size());
}
std::size_t CalculationWorkspace::add(const std::string &name) {
    const auto canonical = language::canonicalGreekIdentifier(name);
    if (!allowedName(canonical))
        throw std::invalid_argument("Invalid name: constants, functions and A1 etc are reserved");
    for (std::size_t i = 0; i < parameters_.size(); ++i)
        if (parameters_[i].name == canonical)
            return i;
    if (parameters_.size() >= maximum_)
        throw std::length_error("Workspace parameter memory limit reached");
    parameters_.push_back({canonical, "", "1", "", ""});
    return parameters_.size() - 1;
}
void CalculationWorkspace::remove(const std::string &name) {
    const auto canonical = language::canonicalGreekIdentifier(name);
    auto i = std::find_if(parameters_.begin(), parameters_.end(),
                          [&](const auto &p) { return p.name == canonical; });
    if (i == parameters_.end())
        throw std::invalid_argument("Unknown parameter");
    parameters_.erase(i);
}
void CalculationWorkspace::discover(const AstNode &expression) {
    std::vector<std::string> names;
    auto collect = [&](auto &self, const AstNode &n) -> void {
        if (n.type == NodeType::Variable && !constantName(n.text) &&
            std::find(names.begin(), names.end(), n.text) == names.end())
            names.push_back(n.text);
        if (n.left)
            self(self, *n.left);
        if (n.right)
            self(self, *n.right);
        for (const auto &a : n.arguments)
            self(self, *a);
    };
    collect(collect, expression);
    std::size_t added = 0;
    for (const auto &name : names) {
        if (!allowedName(name))
            throw std::invalid_argument("Invalid parameter name");
        if (std::none_of(parameters_.begin(), parameters_.end(),
                         [&](const auto &p) { return p.name == name; }))
            ++added;
    }
    if (added > maximum_ - std::min(maximum_, parameters_.size()))
        throw std::length_error("Workspace parameter memory limit reached");
    for (const auto &name : names)
        add(name);
}
std::unique_ptr<AstNode> CalculationWorkspace::parse(const std::string &text,
                                                     const EngineLimits &limits) {
    if (text.empty() || text.size() > limits.maxInputLength)
        throw std::length_error("Workspace input length limit exceeded");
    auto tokens = tokenize(text, true);
    if (tokens.size() > limits.maxTokens + 1)
        throw std::length_error("Workspace token limit exceeded");
    // Check recursion-producing syntax before invoking the recursive parser.
    std::size_t nesting = 0, run = 0;
    for (const auto &t : tokens) {
        if (t.type == TokenType::LeftParen || t.type == TokenType::LeftBracket)
            ++nesting;
        if (t.type == TokenType::RightParen || t.type == TokenType::RightBracket) {
            if (nesting)
                --nesting;
        }
        if (t.type == TokenType::Operator && (t.text == "^" || t.text == "-" || t.text == "+"))
            ++run;
        else if (t.type != TokenType::Operator)
            run = 0;
        if (nesting > 12 || run > 12)
            throw std::length_error("Workspace parser nesting limit exceeded");
    }
    std::vector<Token> expanded;
    for (const auto &t : tokens) {
        if (!expanded.empty()) {
            const auto p = expanded.back().type;
            const bool end = p == TokenType::Number || p == TokenType::Identifier ||
                             p == TokenType::RightParen || p == TokenType::RightBracket;
            const bool begin = t.type == TokenType::Number || t.type == TokenType::Identifier ||
                               t.type == TokenType::LeftParen || t.type == TokenType::LeftBracket;
            if (end && begin && !(p == TokenType::Identifier && t.type == TokenType::LeftParen))
                expanded.push_back({TokenType::Operator, "*", t.position});
        }
        expanded.push_back(t);
    }
    auto result = Parser(expanded, 16).parse();
    std::size_t count = 0;
    checkTree(*result, limits, count);
    return result;
}
std::unique_ptr<AstNode> CalculationWorkspace::constant(const std::string &text) {
    if (text.size() > 128)
        throw std::length_error("Workspace input length limit exceeded");
    for (unsigned char c : text)
        if (c < 32 || c == 127)
            throw std::invalid_argument("Parameter value cannot contain control characters");
    const auto tokens = tokenize(text, true);
    for (std::size_t i = 0; i < tokens.size(); ++i)
        if (tokens[i].type == TokenType::Number) {
            const auto &number = tokens[i].text;
            const auto dot = number.find('.');
            if (dot != std::string::npos &&
                (dot + 1 == number.size() || number[dot + 1] < '0' || number[dot + 1] > '9'))
                throw std::invalid_argument("Invalid decimal: digit required after '.'");
            if (i && tokens[i - 1].type == TokenType::Number)
                throw std::invalid_argument("Invalid number: use an explicit operator");
        }
    auto ast = parse(text, {128, 128, 256, 16, 1024});
    auto validate = [&](auto &self, AstNode &n) -> void {
        if (n.type == NodeType::Variable && n.text == "j")
            n.text = "i";
        if (n.type == NodeType::Variable && n.text != "pi" && n.text != "e" && n.text != "i")
            throw std::invalid_argument("Parameter value must be constant");
        if (n.type == NodeType::FunctionCall) {
            static const std::vector<std::string> functions = {"sin",  "cos",  "tan",  "asin",
                                                               "acos", "atan", "sqrt", "exp",
                                                               "ln",   "log",  "abs",  "complex"};
            if (std::find(functions.begin(), functions.end(), n.text) == functions.end())
                throw std::invalid_argument("Parameter value must be a scalar constant");
        }
        if (n.left)
            self(self, *n.left);
        if (n.right)
            self(self, *n.right);
        for (const auto &a : n.arguments)
            self(self, *a);
        const auto z = evaluateComplexAst(n, {}, AngleMode::Radians);
        if (!std::isfinite(z.real()) || !std::isfinite(z.imag()))
            throw std::invalid_argument("Nonfinite parameter value or intermediate result");
    };
    validate(validate, *ast);
    return ast;
}
void CalculationWorkspace::set(const std::string &name, const std::string &value) {
    if (!value.empty())
        constant(value);
    auto index = add(language::canonicalGreekIdentifier(name));
    auto candidate = parameters_[index];
    candidate.value = value.find('j') == std::string::npos ? value : astToString(*constant(value));
    if (!value.empty() && (!candidate.minimum.empty() || !candidate.maximum.empty())) {
        auto z = evaluateComplexAst(*constant(value), {}, AngleMode::Radians);
        if (z.imag() != 0)
            throw std::invalid_argument("A bounded parameter must be real");
        if ((!candidate.minimum.empty() &&
             z.real() <
                 evaluateComplexAst(*constant(candidate.minimum), {}, AngleMode::Radians).real()) ||
            (!candidate.maximum.empty() &&
             z.real() >
                 evaluateComplexAst(*constant(candidate.maximum), {}, AngleMode::Radians).real()))
            throw std::invalid_argument("Parameter outside its range");
    }
    parameters_[index] = std::move(candidate);
}
void CalculationWorkspace::range(const std::string &name, const std::string &minimum,
                                 const std::string &maximum, const std::string &step) {
    auto real = [](const std::string &text) {
        auto z = evaluateComplexAst(*constant(text), {}, AngleMode::Radians);
        if (z.imag() != 0)
            throw std::invalid_argument("Range/step must be real");
        return z.real();
    };
    if (real(step) <= 0)
        throw std::invalid_argument("Step must be positive");
    if (!minimum.empty())
        real(minimum);
    if (!maximum.empty())
        real(maximum);
    if (!minimum.empty() && !maximum.empty() && real(minimum) > real(maximum))
        throw std::invalid_argument("Range minimum exceeds maximum");
    auto index = add(name);
    const auto &p = parameters_[index];
    if (!p.value.empty() && (!minimum.empty() || !maximum.empty())) {
        auto z = evaluateComplexAst(*constant(p.value), {}, AngleMode::Radians);
        if (z.imag() != 0)
            throw std::invalid_argument("Complex parameter cannot have a real slider range");
        if ((!minimum.empty() && z.real() < real(minimum)) ||
            (!maximum.empty() && z.real() > real(maximum)))
            throw std::invalid_argument("Existing value outside range");
    }
    parameters_[index].minimum = minimum;
    parameters_[index].maximum = maximum;
    parameters_[index].step = step;
}
void CalculationWorkspace::adjust(std::size_t index, int direction) {
    if (direction != 1 && direction != -1)
        throw std::invalid_argument("Adjustment direction must be +/-1");
    auto &p = parameters_.at(index);
    auto initial = p.value.empty() ? (p.minimum.empty() ? "0" : p.minimum) : p.value;
    auto ast = AstNode::makeBinary(direction > 0 ? "+" : "-", constant(initial), constant(p.step));
    auto decimal = [&](auto &self, const AstNode &n) -> bool {
        if (n.type == NodeType::Number && n.numberValue.kind() == NumberKind::DecimalLiteral)
            return true;
        if (n.left && self(self, *n.left))
            return true;
        if (n.right && self(self, *n.right))
            return true;
        for (const auto &a : n.arguments)
            if (self(self, *a))
                return true;
        return false;
    };
    CalculatorEngine exact({512, 256, 256, 24, 128});
    if (decimal(decimal, *ast) &&
        evaluateComplexAst(*constant(initial), {}, AngleMode::Radians).imag() == 0) {
        exact.setCertifiedMode(true);
        exact.setCertifiedDigits(48);
    }
    auto answer = exact.executeAst(*ast);
    if (!answer)
        throw std::runtime_error(answer.message());
    auto text = answer.value().resultExpression;
    auto z = evaluateComplexAst(*answer.value().resultAst, {}, AngleMode::Radians);
    if (!std::isfinite(z.real()) || !std::isfinite(z.imag()))
        throw std::invalid_argument("Nonfinite parameter adjustment");
    if (!p.minimum.empty() &&
        z.real() < evaluateComplexAst(*constant(p.minimum), {}, AngleMode::Radians).real())
        text = p.minimum;
    if (!p.maximum.empty() &&
        z.real() > evaluateComplexAst(*constant(p.maximum), {}, AngleMode::Radians).real())
        text = p.maximum;
    set(p.name, text);
}
std::string CalculationWorkspace::snapshot() const {
    std::string text = "@advanced/v1\n";
    for (const auto &p : parameters_)
        text += p.name + "|" + p.value + "|" + p.minimum + "|" + p.maximum + "|" + p.step + "\n";
    return text;
}
void CalculationWorkspace::restore(const std::string &text) {
    if (text.rfind("@advanced/v1\n", 0) != 0 || text.size() > 400 * 1024)
        throw std::invalid_argument("Invalid workspace snapshot");
    CalculationWorkspace candidate(maximum_);
    std::size_t start = std::string("@advanced/v1\n").size();
    while (start < text.size()) {
        auto end = text.find('\n', start);
        if (end == std::string::npos)
            throw std::invalid_argument("Incomplete workspace snapshot");
        auto line = text.substr(start, end - start);
        std::vector<std::string> parts;
        std::size_t from = 0;
        for (unsigned k = 0; k < 4; ++k) {
            auto sep = line.find('|', from);
            if (sep == std::string::npos)
                throw std::invalid_argument("Invalid workspace parameter record");
            parts.push_back(line.substr(from, sep - from));
            from = sep + 1;
        }
        parts.push_back(line.substr(from));
        parts[0] = language::canonicalGreekIdentifier(parts[0]);
        if (parts.back().find('|') != std::string::npos)
            throw std::invalid_argument("Invalid workspace parameter record");
        if (std::any_of(candidate.parameters_.begin(), candidate.parameters_.end(),
                        [&](const auto &p) { return p.name == parts[0]; }))
            throw std::invalid_argument("Duplicate workspace parameter record");
        candidate.set(parts[0], parts[1]);
        candidate.range(parts[0], parts[2], parts[3], parts[4]);
        start = end + 1;
    }
    parameters_ = std::move(candidate.parameters_);
}
std::unique_ptr<AstNode> CalculationWorkspace::substitute(const AstNode &input,
                                                          AngleMode valueAngle) const {
    // A calculation commonly visits the same few parameters many times. Keep all
    // lookup state local to this pass so edits/restores can never leave stale data.
    std::vector<const Parameter *> ordered;
    std::vector<std::string> initialNames;
    struct CachedParameter {
        const Parameter *parameter;
        std::unique_ptr<AstNode> parsed;
    };
    std::unordered_map<std::string, CachedParameter> parameterMemo;
    auto parameterFor = [&](const std::string &name) -> const Parameter * {
        if (initialNames.size() < 3) {
            auto found = std::find_if(parameters_.begin(), parameters_.end(),
                                      [&](const auto &p) { return p.name == name; });
            if (std::find(initialNames.begin(), initialNames.end(), name) == initialNames.end())
                initialNames.push_back(name);
            return found == parameters_.end() ? nullptr : &*found;
        }
        if (ordered.empty()) {
            ordered.reserve(parameters_.size());
            for (const auto &p : parameters_)
                ordered.push_back(&p);
            std::sort(ordered.begin(), ordered.end(),
                      [](const auto *a, const auto *b) { return a->name < b->name; });
        }
        auto found = std::lower_bound(ordered.begin(), ordered.end(), name,
                                      [](const auto *p, const auto &key) { return p->name < key; });
        return found != ordered.end() && (*found)->name == name ? *found : nullptr;
    };
    auto replace = [&](auto &self, const AstNode &n,
                       const std::vector<std::string> &bound) -> std::unique_ptr<AstNode> {
        if (n.type == NodeType::Variable &&
            std::find(bound.begin(), bound.end(), n.text) == bound.end()) {
            auto foundParameter = parameterMemo.find(n.text);
            if (foundParameter == parameterMemo.end())
                foundParameter =
                    parameterMemo.emplace(n.text, CachedParameter{parameterFor(n.text), nullptr})
                        .first;
            auto &cached = foundParameter->second;
            const auto *p = cached.parameter;
            if (p && !p->value.empty()) {
                if (!cached.parsed)
                    cached.parsed = constant(p->value);
                auto value = cloneAst(*cached.parsed);
                return valueAngle == AngleMode::Degrees ? angleAdjustedAst(*value, valueAngle)
                                                        : std::move(value);
            }
        }
        // Shallow copy, then rebuild descendants with lexical binding protection.
        auto result = std::make_unique<AstNode>();
        result->type = n.type;
        result->text = n.text;
        result->numberValue = n.numberValue;
        if (n.left)
            result->left = self(self, *n.left, bound);
        if (n.right)
            result->right = self(self, *n.right, bound);
        auto protectedNames = bound;
        auto positions = selectors(n);
        for (auto i : positions)
            if (i < n.arguments.size())
                symbolNames(*n.arguments[i], protectedNames);
        for (std::size_t i = 0; i < n.arguments.size(); ++i) {
            if (std::find(positions.begin(), positions.end(), i) != positions.end())
                result->arguments.push_back(cloneAst(*n.arguments[i]));
            else {
                auto scope = i == 0 ? protectedNames : bound;
                if (n.text == "doubleintegrate" && n.arguments.size() == 7 && (i == 2 || i == 3))
                    symbolNames(*n.arguments[4], scope);
                result->arguments.push_back(self(self, *n.arguments[i], scope));
            }
        }
        return result;
    };
    return replace(replace, input, {});
}
Result<CalculationResult> CalculationWorkspace::calculate(CalculatorEngine &engine,
                                                          const AstNode &input) const noexcept {
    try {
        auto resolved = substitute(input);
        auto result = engine.executeAst(*resolved);
        if (!result)
            return result;
        const auto angle = engine.angleMode();
        auto evaluated = substitute(*result.value().resultAst, angle);
        if (!astEquals(*evaluated, *result.value().resultAst)) {
            // The first pass has already converted trigonometric arguments to radians.
            // Convert newly inserted parameter expressions once, and never convert the
            // derivative/integral result a second time.
            engine.setAngleMode(AngleMode::Radians);
            auto next = engine.executeAst(*evaluated);
            engine.setAngleMode(angle);
            if (!next)
                return next;
            for (const auto &condition : result.value().conditions)
                if (std::find(next.value().conditions.begin(), next.value().conditions.end(),
                              condition) == next.value().conditions.end())
                    next.value().conditions.push_back(condition);
            next.value().backend = result.value().backend;
            result = std::move(next);
        }
        return result;
    } catch (const std::exception &e) {
        return Result<CalculationResult>::failure(ErrorCode::DomainError, e.what());
    }
}
}
