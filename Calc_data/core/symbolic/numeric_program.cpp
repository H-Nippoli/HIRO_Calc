#include "numeric_program.hpp"
#include "../number/modulo.hpp"
#include <algorithm>
#include "../complex_evaluator.hpp"
#include <cmath>
#include <limits>
#include <stdexcept>

namespace {
template <class T> T integerPower(T value, int exponent) {
    if (exponent == 0 && value == T(0))
        return std::pow(value, exponent);
    if (exponent < 0)
        value = T(1) / value;
    unsigned n = exponent < 0 ? unsigned(-exponent) : unsigned(exponent);
    T result(1);
    while (n) {
        if (n & 1)
            result *= value;
        n >>= 1;
        if (n)
            value *= value;
    }
    return result;
}
}
NumericProgram::NumericProgram(const AstNode &expression, const std::string &variable,
                               const std::string &secondVariable)
    : variable_(variable), secondVariable_(secondVariable) {
    compile(expression, 0);
    std::size_t size = 0;
    for (const auto &instruction : code_) {
        const auto op = instruction.op;
        if (op == Op::Constant || op == Op::Variable || op == Op::SecondVariable)
            ++size;
        else if (op >= Op::Add && op <= Op::Power)
            --size;
        stackSize_ = std::max(stackSize_, size);
    }
    if (realConstants_)
        realStack_.resize(stackSize_);
    else
        complexStack_.resize(stackSize_);
}
bool NumericProgram::depends(const AstNode &node) const {
    if (node.type == NodeType::Variable && (node.text == variable_ || node.text == secondVariable_))
        return true;
    if (node.left && depends(*node.left))
        return true;
    if (node.right && depends(*node.right))
        return true;
    for (const auto &arg : node.arguments)
        if (depends(*arg))
            return true;
    return false;
}
void NumericProgram::compile(const AstNode &node, unsigned depth) {
    if (depth > 64 || code_.size() > 1024)
        throw std::runtime_error("Numeric program size limit");
    if (!depends(node)) {
        auto value = evaluateComplexAst(node, {}, AngleMode::Radians);
        realConstants_ = realConstants_ && value.imag() == 0;
        code_.push_back({Op::Constant, value});
        return;
    }
    if (node.type == NodeType::Variable) {
        code_.push_back({node.text == variable_ ? Op::Variable : Op::SecondVariable});
        return;
    }
    if (node.type == NodeType::UnaryOperation) {
        compile(*node.left, depth + 1);
        if (node.text == "-")
            code_.push_back({Op::Negate});
        else if (node.text != "+")
            throw std::runtime_error("Unsupported numeric unary operator");
        return;
    }
    if (node.type == NodeType::BinaryOperation) {
        compile(*node.left, depth + 1);
        if (node.text == "^" && node.right->type == NodeType::Number) {
            double exponent = node.right->numberValue.toDouble();
            if (std::isfinite(exponent) && exponent == std::floor(exponent) &&
                std::abs(exponent) <= 32) {
                code_.push_back({Op::IntegerPower, exponent});
                return;
            }
        }
        compile(*node.right, depth + 1);
        Op op;
        if (node.text == "+")
            op = Op::Add;
        else if (node.text == "-")
            op = Op::Subtract;
        else if (node.text == "*")
            op = Op::Multiply;
        else if (node.text == "/")
            op = Op::Divide;
        else if (node.text == "^")
            op = Op::Power;
        else
            throw std::runtime_error("Unsupported numeric binary operator");
        code_.push_back({op});
        return;
    }
    if (node.type == NodeType::FunctionCall && node.text == "mod") {
        if (node.arguments.size() != 2 || !node.arguments[0] || !node.arguments[1])
            throw std::runtime_error("mod requires exactly two numeric arguments");
        compile(*node.arguments[0], depth + 1);
        compile(*node.arguments[1], depth + 1);
        code_.push_back({Op::Mod});
        return;
    }
    if (node.type != NodeType::FunctionCall || node.arguments.size() != 1)
        throw std::runtime_error("Complex evaluation requires one function argument");
    compile(*node.arguments[0], depth + 1);
    const std::pair<const char *, Op> functions[] = {
        {"sin", Op::Sin}, {"cos", Op::Cos}, {"tan", Op::Tan}, {"sqrt", Op::Sqrt},
        {"ln", Op::Ln},   {"log", Op::Log}, {"exp", Op::Exp}, {"abs", Op::Abs}};
    for (const auto &f : functions)
        if (node.text == f.first) {
            code_.push_back({f.second});
            return;
        }
    throw std::runtime_error("Unsupported function in complex evaluation: " + node.text);
}
double NumericProgram::realValue(double x, double second) {
    std::size_t size = 0;
    for (const auto &instruction : code_) {
        auto op = instruction.op;
        if (op == Op::Constant) {
            realStack_[size++] = instruction.value.real();
            continue;
        }
        if (op == Op::Variable) {
            realStack_[size++] = x;
            continue;
        }
        if (op == Op::SecondVariable) {
            realStack_[size++] = second;
            continue;
        }
        if (op >= Op::Add && op <= Op::Power) {
            double b = realStack_[--size];
            double &a = realStack_[size - 1];
            switch (op) {
            case Op::Add:
                a += b;
                break;
            case Op::Subtract:
                a -= b;
                break;
            case Op::Multiply:
                a *= b;
                break;
            case Op::Divide:
                if (b == 0)
                    throw std::runtime_error("Complex division by zero");
                a /= b;
                break;
            case Op::Power:
                a = std::pow(a, b);
                break;
            case Op::Mod:
                a = dentaku::number::realModulo(a, b);
                break;
            default:
                break;
            }
        } else {
            double &a = realStack_[size - 1];
            switch (op) {
            case Op::Negate:
                a = -a;
                break;
            case Op::IntegerPower:
                a = integerPower(a, int(instruction.value.real()));
                break;
            case Op::Sin:
                a = std::sin(a);
                break;
            case Op::Cos:
                a = std::cos(a);
                break;
            case Op::Tan:
                a = std::tan(a);
                break;
            case Op::Sqrt:
                a = std::sqrt(a);
                break;
            case Op::Ln:
                a = std::log(a);
                break;
            case Op::Log:
                a = std::log10(a);
                break;
            case Op::Exp:
                a = std::exp(a);
                break;
            case Op::Abs:
                a = std::abs(a);
                break;
            default:
                break;
            }
        }
        // Restart with complex arithmetic before a domain crossing can be hidden by abs, etc.
        if (!std::isfinite(realStack_[size - 1]))
            return std::numeric_limits<double>::quiet_NaN();
    }
    return realStack_[0];
}
std::complex<double> NumericProgram::complexValue(double x, double second) {
    std::size_t size = 0;
    for (const auto &instruction : code_) {
        auto op = instruction.op;
        if (op == Op::Constant) {
            complexStack_[size++] = instruction.value;
            continue;
        }
        if (op == Op::Variable) {
            complexStack_[size++] = x;
            continue;
        }
        if (op == Op::SecondVariable) {
            complexStack_[size++] = second;
            continue;
        }
        if (op >= Op::Add && op <= Op::Power) {
            auto b = complexStack_[--size];
            auto &a = complexStack_[size - 1];
            switch (op) {
            case Op::Add:
                a += b;
                break;
            case Op::Subtract:
                a -= b;
                break;
            case Op::Multiply:
                a *= b;
                break;
            case Op::Divide:
                if (b == std::complex<double>{})
                    throw std::runtime_error("Complex division by zero");
                a /= b;
                break;
            case Op::Power:
                a = std::pow(a, b);
                break;
            case Op::Mod:
                if (a.imag() != 0 || b.imag() != 0)
                    throw std::runtime_error("mod requires real arguments");
                a = {dentaku::number::realModulo(a.real(), b.real()), 0};
                break;
            default:
                break;
            }
        } else {
            auto &a = complexStack_[size - 1];
            switch (op) {
            case Op::Negate:
                a = -a;
                break;
            case Op::IntegerPower:
                a = integerPower(a, int(instruction.value.real()));
                break;
            case Op::Sin:
                a = std::sin(a);
                break;
            case Op::Cos:
                a = std::cos(a);
                break;
            case Op::Tan:
                a = std::tan(a);
                break;
            case Op::Sqrt:
                a = std::sqrt(a);
                break;
            case Op::Ln:
                a = std::log(a);
                break;
            case Op::Log:
                a = std::log10(a);
                break;
            case Op::Exp:
                a = std::exp(a);
                break;
            case Op::Abs:
                a = std::abs(a);
                break;
            default:
                break;
            }
        }
    }
    return complexStack_[0];
}
std::complex<double> NumericProgram::evaluate(double x, double second) {
    if (realConstants_) {
        double value = realValue(x, second);
        if (std::isfinite(value))
            return {value, 0};
    }
    if (complexStack_.empty())
        complexStack_.resize(stackSize_);
    return complexValue(x, second);
}
