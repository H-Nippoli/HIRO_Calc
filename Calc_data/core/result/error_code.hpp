#pragma once

enum class ErrorCode {
    None,
    SyntaxError,
    DivisionByZero,
    DomainError,
    IntegerOverflow,
    ExpressionTooLarge,
    RecursionLimit,
    UnsupportedExpression,
    NotPolynomial,
    IterationLimit,
    NumericalFailure,
    InternalError
};
