#include "latex_engine.hpp"

Result<LatexCalculationResult> LatexEngine::execute(std::string_view input) const noexcept {
    try {
        if (input.size() > engine_.limits().maxInputLength)
            return Result<LatexCalculationResult>::failure(ErrorCode::ExpressionTooLarge,
                                                           "Input limit exceeded");
        auto calculation = engine_.execute(latexToInternal(input));
        if (!calculation)
            return Result<LatexCalculationResult>::failure(calculation.errorCode(),
                                                           calculation.message());
        LatexCalculationResult result;
        static_cast<CalculationResult &>(result) = calculation.takeValue();
        result.parsedLatex = astToLatex(*result.parsedAst);
        result.resultLatex = astToLatex(*result.resultAst);
        result.resourceUsage.inputLength = input.size();
        if (result.parsedLatex.size() > engine_.limits().maxOutputLength ||
            result.resultLatex.size() > engine_.limits().maxOutputLength)
            return Result<LatexCalculationResult>::failure(ErrorCode::ExpressionTooLarge,
                                                           "LaTeX output limit exceeded");
        return Result<LatexCalculationResult>::success(std::move(result));
    } catch (const std::exception &error) {
        return Result<LatexCalculationResult>::failure(ErrorCode::SyntaxError, error.what());
    } catch (...) {
        return Result<LatexCalculationResult>::failure(ErrorCode::InternalError,
                                                       "LaTeX adapter failure");
    }
}
