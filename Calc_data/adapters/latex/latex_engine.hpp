#pragma once
#include "core/engine/calculator_engine.hpp"
#include "latex_frontend.hpp"

struct LatexCalculationResult : CalculationResult {
    std::string parsedLatex;
    std::string resultLatex;
};

// Optional exchange adapter. Never needed for editor, graph or core evaluation.
class LatexEngine {
  public:
    explicit LatexEngine(EngineLimits limits = {}) : engine_(limits) {}
    void resetSession() noexcept {
        engine_.resetSession();
    }
    Result<LatexCalculationResult> execute(std::string_view input) const noexcept;

  private:
    CalculatorEngine engine_;
};
