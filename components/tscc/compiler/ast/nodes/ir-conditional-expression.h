/**
 * @file ir-conditional-expression.h
 * @brief Generated ConditionalExpression production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_CONDITIONAL_EXPRESSION_H
#define TSCC_AST_NODES_IR_CONDITIONAL_EXPRESSION_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Evaluates exactly one branch after testing the condition.
 */
class ConditionalExpression final : public SyntaxNode<Kind::CONDITIONAL_EXPRESSION> {
public:

    using SyntaxNode<Kind::CONDITIONAL_EXPRESSION>::SyntaxNode;

    /**
     * @brief Inspect the condition child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* Condition() const noexcept {
        return Child(0);
    }

    /**
     * @brief Inspect the question token child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* QuestionToken() const noexcept {
        return Child(1);
    }

    /**
     * @brief Inspect the when true child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* WhenTrue() const noexcept {
        return Child(2);
    }

    /**
     * @brief Inspect the colon token child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* ColonToken() const noexcept {
        return Child(3);
    }

    /**
     * @brief Inspect the when false child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* WhenFalse() const noexcept {
        return Child(4);
    }
};

}

#endif
