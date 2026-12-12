/**
 * @file pp-binary-operator.h
 * @brief Associates a binary preprocessing operator with precedence and its evaluator.
 */

#ifndef GLSL_PP_BINARY_OPERATOR_H
#define GLSL_PP_BINARY_OPERATOR_H

namespace GLSL {

/**
 * @brief Associates a binary preprocessing operator with precedence and its evaluator.
 */
struct TBinop {
    /**
     * @brief Preprocessing token kind handled by this record.
     */
    int token_;

    /**
     * @brief Binding precedence used by the conditional-expression evaluator.
     */
    int precedence_;

    /**
     * @brief Evaluator callback for this unary or binary operator.
     */
    int (*op_)(int, int);
};

}  // namespace GLSL

#endif
