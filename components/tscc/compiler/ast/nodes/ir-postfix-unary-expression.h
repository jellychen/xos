/**
 * @file ir-postfix-unary-expression.h
 * @brief Generated PostfixUnaryExpression production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_POSTFIX_UNARY_EXPRESSION_H
#define TSCC_AST_NODES_IR_POSTFIX_UNARY_EXPRESSION_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Updates a reference after capturing its previous value.
 */
class PostfixUnaryExpression final : public SyntaxNode<Kind::POSTFIX_UNARY_EXPRESSION> {
public:

    using SyntaxNode<Kind::POSTFIX_UNARY_EXPRESSION>::SyntaxNode;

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
