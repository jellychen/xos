/**
 * @file pp-binary-operator.h
 * @brief Associates a binary preprocessing operator with precedence and its evaluator.
 */

#ifndef TSCC_PP_BINARY_OPERATOR_H
#define TSCC_PP_BINARY_OPERATOR_H

namespace XOS::TSCC::PP {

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

}  // namespace XOS::TSCC::PP

#endif
