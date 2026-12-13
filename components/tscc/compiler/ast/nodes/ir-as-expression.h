/**
 * @file ir-as-expression.h
 * @brief Generated AsExpression production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_AS_EXPRESSION_H
#define TSCC_AST_NODES_IR_AS_EXPRESSION_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Asserts a static type while preserving the runtime operand.
 */
class AsExpression final : public SyntaxNode<Kind::AS_EXPRESSION> {
public:

    using SyntaxNode<Kind::AS_EXPRESSION>::SyntaxNode;

    /**
     * @brief Inspect the operand child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* Operand() const noexcept {
        return Child(0);
    }

    /**
     * @brief Inspect the asserted type child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* AssertedType() const noexcept {
        return Child(1);
    }
};

}

#endif
