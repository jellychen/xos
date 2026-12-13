/**
 * @file ir-parenthesized-expression.h
 * @brief Generated ParenthesizedExpression production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_PARENTHESIZED_EXPRESSION_H
#define TSCC_AST_NODES_IR_PARENTHESIZED_EXPRESSION_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Preserves explicit grouping and evaluation order.
 */
class ParenthesizedExpression final : public SyntaxNode<Kind::PARENTHESIZED_EXPRESSION> {
public:

    using SyntaxNode<Kind::PARENTHESIZED_EXPRESSION>::SyntaxNode;

    /**
     * @brief Inspect the inner child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* Inner() const noexcept {
        return Child(0);
    }
};

}

#endif
