#include "core/api/c_api.h"
#include "core/engine/calculator_engine.hpp"
#ifdef DENTAKU_C_API_LATEX
#include "adapters/latex/latex_engine.hpp"
using ApiEngine = LatexEngine;
#else
using ApiEngine = CalculatorEngine;
#endif

#include <cstring>
#include <new>
#include <sstream>
#include <string>

struct dentaku_engine {
    ApiEngine engine;
    std::string last_error;
    explicit dentaku_engine(const EngineLimits &limits) : engine(limits) {}
};

namespace {
dentaku_error_code convert(ErrorCode code) {
    switch (code) {
    case ErrorCode::None:
        return DENTAKU_OK;
    case ErrorCode::SyntaxError:
        return DENTAKU_SYNTAX_ERROR;
    case ErrorCode::DivisionByZero:
        return DENTAKU_DIVISION_BY_ZERO;
    case ErrorCode::DomainError:
        return DENTAKU_DOMAIN_ERROR;
    case ErrorCode::IntegerOverflow:
        return DENTAKU_INTEGER_OVERFLOW;
    case ErrorCode::ExpressionTooLarge:
        return DENTAKU_EXPRESSION_TOO_LARGE;
    case ErrorCode::RecursionLimit:
        return DENTAKU_RECURSION_LIMIT;
    case ErrorCode::UnsupportedExpression:
        return DENTAKU_UNSUPPORTED_EXPRESSION;
    case ErrorCode::NotPolynomial:
        return DENTAKU_NOT_POLYNOMIAL;
    case ErrorCode::IterationLimit:
        return DENTAKU_ITERATION_LIMIT;
    case ErrorCode::NumericalFailure:
        return DENTAKU_NUMERICAL_FAILURE;
    case ErrorCode::InternalError:
        return DENTAKU_INTERNAL_ERROR;
    }
    return DENTAKU_INTERNAL_ERROR;
}

bool copy_text(const std::string &source, char *destination, size_t capacity) {
    if (!destination || capacity == 0)
        return source.empty();
    if (capacity <= source.size())
        return false;
    std::memcpy(destination, source.c_str(), source.size() + 1);
    return true;
}

std::string join_conditions(const std::vector<std::string> &conditions) {
    std::ostringstream output;
    for (size_t index = 0; index < conditions.size(); ++index) {
        if (index != 0)
            output << "\n";
        output << conditions[index];
    }
    return output.str();
}
} // namespace

const char *dentaku_version(void) {
    return "11.0.0";
}

const char *dentaku_error_name(dentaku_error_code code) {
    switch (code) {
    case DENTAKU_OK:
        return "ok";
    case DENTAKU_SYNTAX_ERROR:
        return "syntax_error";
    case DENTAKU_DIVISION_BY_ZERO:
        return "division_by_zero";
    case DENTAKU_DOMAIN_ERROR:
        return "domain_error";
    case DENTAKU_INTEGER_OVERFLOW:
        return "integer_overflow";
    case DENTAKU_EXPRESSION_TOO_LARGE:
        return "expression_too_large";
    case DENTAKU_RECURSION_LIMIT:
        return "recursion_limit";
    case DENTAKU_UNSUPPORTED_EXPRESSION:
        return "unsupported_expression";
    case DENTAKU_NOT_POLYNOMIAL:
        return "not_polynomial";
    case DENTAKU_ITERATION_LIMIT:
        return "iteration_limit";
    case DENTAKU_NUMERICAL_FAILURE:
        return "numerical_failure";
    case DENTAKU_INTERNAL_ERROR:
        return "internal_error";
    case DENTAKU_INVALID_ARGUMENT:
        return "invalid_argument";
    case DENTAKU_BUFFER_TOO_SMALL:
        return "buffer_too_small";
    }
    return "unknown_error";
}

dentaku_limits dentaku_default_limits(void) {
    const EngineLimits values;
    return {values.maxInputLength, values.maxTokens, values.maxNodes, values.maxTreeDepth,
            values.maxOutputLength};
}

dentaku_engine *dentaku_engine_create(const dentaku_limits *limits) {
    EngineLimits values;
    if (limits) {
        values.maxInputLength = limits->max_input_length;
        values.maxTokens = limits->max_tokens;
        values.maxNodes = limits->max_nodes;
        values.maxTreeDepth = limits->max_tree_depth;
        values.maxOutputLength = limits->max_output_length;
    }
    try {
        return new dentaku_engine(values);
    } catch (...) {
        return nullptr;
    }
}

void dentaku_engine_destroy(dentaku_engine *engine) {
    delete engine;
}
void dentaku_engine_reset(dentaku_engine *engine) {
    if (engine) {
        engine->engine.resetSession();
        engine->last_error.clear();
    }
}

const char *dentaku_engine_last_error(const dentaku_engine *engine) {
    return engine ? engine->last_error.c_str() : "invalid engine";
}

dentaku_error_code dentaku_engine_execute(dentaku_engine *engine, const char *input, char *result,
                                          size_t result_capacity, char *latex,
                                          size_t latex_capacity, char *conditions,
                                          size_t conditions_capacity, dentaku_result_info *info) {
    if (!engine || !input)
        return DENTAKU_INVALID_ARGUMENT;
    const auto calculation = engine->engine.execute(input);
    if (!calculation) {
        engine->last_error = calculation.message();
        return convert(calculation.errorCode());
    }
    const auto &value = calculation.value();
#ifdef DENTAKU_C_API_LATEX
    const std::string &latex_text = value.resultLatex;
#else
    const std::string latex_text;
#endif
    const std::string condition_text = join_conditions(value.conditions);
    if (info) {
        info->required_result_bytes = value.resultExpression.size() + 1;
        info->required_latex_bytes = latex_text.size() + 1;
        info->required_conditions_bytes = condition_text.size() + 1;
        info->token_count = value.resourceUsage.tokenCount;
        info->input_node_count = value.resourceUsage.inputNodeCount;
        info->output_node_count = value.resourceUsage.outputNodeCount;
        info->maximum_tree_depth = value.resourceUsage.maximumTreeDepth;
    }
    if (!copy_text(value.resultExpression, result, result_capacity) ||
        !copy_text(latex_text, latex, latex_capacity) ||
        !copy_text(condition_text, conditions, conditions_capacity)) {
        engine->last_error = "Output buffer is too small";
        return DENTAKU_BUFFER_TOO_SMALL;
    }
    engine->last_error.clear();
    return DENTAKU_OK;
}
