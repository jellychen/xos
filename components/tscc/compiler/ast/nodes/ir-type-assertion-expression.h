/**
 * @file ir-type-assertion-expression.h
 * @brief Generated TypeAssertionExpression production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_TYPE_ASSERTION_EXPRESSION_H
#define TSCC_AST_NODES_IR_TYPE_ASSERTION_EXPRESSION_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Changes the static view of a value without converting it at runtime.
 */
class TypeAssertionExpression final : public SyntaxNode<Kind::TYPE_ASSERTION_EXPRESSION> {
public:

    using SyntaxNode<Kind::TYPE_ASSERTION_EXPRESSION>::SyntaxNode;

    /**
     * @brief Inspect the asserted type child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* AssertedType() const noexcept {
        return Child(0);
    }

    /**
     * @brief Inspect the operand child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* Operand() const noexcept {
        return Child(1);
    }
};

}

#endif
