#pragma once
#include "../ast.hpp"
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

enum class VariableAssumption { Real, Positive, NonNegative, NonZero, Integer };
VariableAssumption parseAssumption(const std::string &name);
std::string assumptionName(VariableAssumption value);

class AssumptionContext {
  public:
    void assume(const std::string &variable, VariableAssumption assumption);
    void forget(const std::string &variable);
    void clear();
    bool has(const std::string &variable, VariableAssumption assumption) const;
    std::vector<std::string> list() const;

  private:
    std::map<std::string, std::set<VariableAssumption>> values_;
};

std::unique_ptr<AstNode> refineWithAssumption(std::unique_ptr<AstNode> expression,
                                              const std::string &variable,
                                              VariableAssumption assumption);
std::unique_ptr<AstNode> refineWithContext(std::unique_ptr<AstNode> expression,
                                           const AssumptionContext &context);
