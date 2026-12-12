/**
 * @file ir-child-role.h
 * @brief Names semantic child edges independently of sibling position.
 */

#ifndef GLSL_IR_CHILD_ROLE_H
#define GLSL_IR_CHILD_ROLE_H

namespace GLSL {

/**
 * @brief SEQUENCE may repeat; each other role occurs at most once per parent.
 *
 * Relative order of named roles is the default upstream traversal order within each family.
 */
enum class IrChildRole {
    /**
     * @brief Ordered aggregate element.
     */
    SEQUENCE,
    /**
     * @brief Child serving as operand.
     */
    OPERAND,
    /**
     * @brief Left operand of a binary operation.
     */
    LEFT,
    /**
     * @brief Right operand of a binary operation.
     */
    RIGHT,
    /**
     * @brief Condition of a selection, switch or loop.
     */
    CONDITION,
    /**
     * @brief Statement or expression selected when the condition is true.
     */
    TRUE_BLOCK,
    /**
     * @brief Statement or expression selected when the condition is false.
     */
    FALSE_BLOCK,
    /**
     * @brief Child serving as body.
     */
    BODY,
    /**
     * @brief Loop expression evaluated at the end of an iteration.
     */
    TERMINAL,
    /**
     * @brief Child serving as expression.
     */
    EXPRESSION,
    /**
     * @brief Child serving as object.
     */
    OBJECT,
};

}  // namespace GLSL

#endif
