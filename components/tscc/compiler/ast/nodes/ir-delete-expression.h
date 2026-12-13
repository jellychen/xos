/**
 * @file ir-delete-expression.h
 * @brief Generated DeleteExpression production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_DELETE_EXPRESSION_H
#define TSCC_AST_NODES_IR_DELETE_EXPRESSION_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Attempts to remove a property and reports whether deletion succeeded.
 */
class DeleteExpression final : public SyntaxNode<Kind::DELETE_EXPRESSION> {
public:

    using SyntaxNode<Kind::DELETE_EXPRESSION>::SyntaxNode;

    /**
     * @brief Inspect the operand child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* Operand() const noexcept {
        return Child(0);
    }
};

}

#endif
