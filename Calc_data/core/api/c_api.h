#ifndef DENTAKU_C_API_H
#define DENTAKU_C_API_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DENTAKU_C_API_VERSION 1

typedef struct dentaku_engine dentaku_engine;

typedef enum dentaku_error_code {
    DENTAKU_OK = 0,
    DENTAKU_SYNTAX_ERROR,
    DENTAKU_DIVISION_BY_ZERO,
    DENTAKU_DOMAIN_ERROR,
    DENTAKU_INTEGER_OVERFLOW,
    DENTAKU_EXPRESSION_TOO_LARGE,
    DENTAKU_RECURSION_LIMIT,
    DENTAKU_UNSUPPORTED_EXPRESSION,
    DENTAKU_NOT_POLYNOMIAL,
    DENTAKU_ITERATION_LIMIT,
    DENTAKU_NUMERICAL_FAILURE,
    DENTAKU_INTERNAL_ERROR,
    DENTAKU_INVALID_ARGUMENT,
    DENTAKU_BUFFER_TOO_SMALL
} dentaku_error_code;

typedef struct dentaku_limits {
    size_t max_input_length;
    size_t max_tokens;
    size_t max_nodes;
    size_t max_tree_depth;
    size_t max_output_length;
} dentaku_limits;

typedef struct dentaku_result_info {
    size_t required_result_bytes;
    size_t required_latex_bytes;
    size_t required_conditions_bytes;
    size_t token_count;
    size_t input_node_count;
    size_t output_node_count;
    size_t maximum_tree_depth;
} dentaku_result_info;

const char *dentaku_version(void);
const char *dentaku_error_name(dentaku_error_code code);
dentaku_limits dentaku_default_limits(void);

dentaku_engine *dentaku_engine_create(const dentaku_limits *limits);
void dentaku_engine_destroy(dentaku_engine *engine);
void dentaku_engine_reset(dentaku_engine *engine);

dentaku_error_code dentaku_engine_execute(dentaku_engine *engine, const char *input, char *result,
                                          size_t result_capacity, char *latex,
                                          size_t latex_capacity, char *conditions,
                                          size_t conditions_capacity, dentaku_result_info *info);

const char *dentaku_engine_last_error(const dentaku_engine *engine);

#ifdef __cplusplus
}
#endif

#endif
