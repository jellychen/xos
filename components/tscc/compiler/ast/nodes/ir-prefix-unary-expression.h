/**
 * @file ir-prefix-unary-expression.h
 * @brief Generated PrefixUnaryExpression production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_PREFIX_UNARY_EXPRESSION_H
#define TSCC_AST_NODES_IR_PREFIX_UNARY_EXPRESSION_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Applies a prefix operator and yields its computed value.
 */
class PrefixUnaryExpression final : public SyntaxNode<Kind::PREFIX_UNARY_EXPRESSION> {
public:

    using SyntaxNode<Kind::PREFIX_UNARY_EXPRESSION>::SyntaxNode;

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
