#pragma once
#include "core/engine/symbolic_backend.hpp"

class GiacBackend final : public SymbolicBackend {
  public:
    bool handles(const AstNode &expression) const override;
    std::unique_ptr<AstNode> evaluate(const AstNode &expression,
                                      const AssumptionContext &assumptions) override;
    const char *name() const override {
        return "giac";
    }
};
