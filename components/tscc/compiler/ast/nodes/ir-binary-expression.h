/**
 * @file ir-binary-expression.h
 * @brief Generated BinaryExpression production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_BINARY_EXPRESSION_H
#define TSCC_AST_NODES_IR_BINARY_EXPRESSION_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Combines left and right operands according to the operator, including short-circuit
 * evaluation.
 */
class BinaryExpression final : public SyntaxNode<Kind::BINARY_EXPRESSION> {
public:

    using SyntaxNode<Kind::BINARY_EXPRESSION>::SyntaxNode;

    /**
     * @brief Inspect the left child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* Left() const noexcept {
        return Child(OperandIndex());
    }

    /**
     * @brief Inspect the operator child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* Operator() const noexcept {
        return Child(Children().size() - 2);
    }

    /**
     * @brief Inspect the right child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* Right() const noexcept {
        return Child(Children().size() - 1);
    }

private:

    /**
     * @brief Skip synthetic JSDoc modifiers attached to a JavaScript assignment.
     * @return Index of the first operand or the child count during recovery.
     */
    [[nodiscard]] size_t OperandIndex() const noexcept {
        size_t index = 0;
        for (const auto* child : Children()) {
            if (child->kind_ != Kind::PRIVATE_KEYWORD && child->kind_ != Kind::PUBLIC_KEYWORD &&
                child->kind_ != Kind::PROTECTED_KEYWORD && child->kind_ != Kind::READONLY_KEYWORD &&
                child->kind_ != Kind::OVERRIDE_KEYWORD) {
                break;
            }
            ++index;
        }
        return index;
    }
};

}

#endif
