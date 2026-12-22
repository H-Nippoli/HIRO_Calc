#pragma once
#include "../ast.hpp"
#include "../symbolic/assumption.hpp"

// Optional in-process backend. The engine does not depend on Giac headers.
class SymbolicBackend {
  public:
    virtual ~SymbolicBackend() = default;
    virtual bool handles(const AstNode &expression) const = 0;
    virtual std::unique_ptr<AstNode> evaluate(const AstNode &expression,
                                              const AssumptionContext &assumptions) = 0;
    virtual const char *name() const = 0;
};
