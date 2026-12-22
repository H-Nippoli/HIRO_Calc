#pragma once
#include "../ast.hpp"
#include <complex>
#include <string>
#include <vector>

// Compiled once per integral. Workspaces are reused; evaluate is not reentrant.
class NumericProgram {
  public:
    NumericProgram(const AstNode &expression, const std::string &variable,
                   const std::string &secondVariable = "");
    std::complex<double> evaluate(double x, double second = 0);

  private:
    enum class Op {
        Constant,
        Variable,
        SecondVariable,
        Negate,
        Add,
        Subtract,
        Multiply,
        Divide,
        Mod,
        Power,
        IntegerPower,
        Sin,
        Cos,
        Tan,
        Sqrt,
        Ln,
        Log,
        Exp,
        Abs
    };
    struct Instruction {
        Op op;
        std::complex<double> value{};
    };
    std::vector<Instruction> code_;
    std::vector<double> realStack_;
    std::vector<std::complex<double>> complexStack_;
    std::string variable_;
    std::string secondVariable_;
    bool realConstants_ = true;
    std::size_t stackSize_ = 0;
    void compile(const AstNode &node, unsigned depth);
    bool depends(const AstNode &node) const;
    double realValue(double x, double second);
    std::complex<double> complexValue(double x, double second);
};
