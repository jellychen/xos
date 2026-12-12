/**
 * @file pp-unary-operator.h
 * @brief Associates a unary preprocessing operator with its evaluator.
 */

#ifndef GLSL_PP_UNARY_OPERATOR_H
#define GLSL_PP_UNARY_OPERATOR_H

namespace GLSL {

/**
 * @brief Associates a unary preprocessing operator with its evaluator.
 */
struct TUnop {
    /**
     * @brief Preprocessing token kind handled by this record.
     */
    int token_;

    /**
     * @brief Evaluator callback for this unary or binary operator.
     */
    int (*op_)(int);
};

}  // namespace GLSL

#endif
