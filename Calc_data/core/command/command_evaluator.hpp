#pragma once
#include "../ast.hpp"
#include "../engine/symbolic_backend.hpp"
#include "../symbolic/assumption.hpp"
#include <cstddef>
#include <memory>
#include <string>
#include <vector>
class CommandEvaluator {
  public:
    explicit CommandEvaluator(AssumptionContext *context = nullptr,
                              SymbolicBackend *backend = nullptr);
    std::unique_ptr<AstNode> evaluate(const AstNode &node) const;
    bool usedBackend() const {
        return usedBackend_;
    }
    const std::vector<std::string> &conditions() const {
        return conditions_;
    }

  private:
    std::unique_ptr<AstNode> evaluateFunction(const AstNode &node) const;
    std::unique_ptr<AstNode> normalize(std::unique_ptr<AstNode> node,
                                       const std::string &variable = "x") const;
    SymbolicBackend *backend_;
    mutable bool usedBackend_ = false;
    mutable AssumptionContext localContext_;
    AssumptionContext *context_;
    mutable std::vector<std::string> conditions_;
    mutable std::size_t sumDepth_ = 0;
    mutable std::size_t remainingSumTerms_ = 0;
};
