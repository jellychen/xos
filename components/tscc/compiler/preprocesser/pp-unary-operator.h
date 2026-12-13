/**
 * @file pp-unary-operator.h
 * @brief Associates a unary preprocessing operator with its evaluator.
 */

#ifndef TSCC_PP_UNARY_OPERATOR_H
#define TSCC_PP_UNARY_OPERATOR_H

namespace XOS::TSCC::PP {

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

}  // namespace XOS::TSCC::PP

#endif
