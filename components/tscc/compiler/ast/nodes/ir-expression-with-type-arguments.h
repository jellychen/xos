/**
 * @file ir-expression-with-type-arguments.h
 * @brief Generated ExpressionWithTypeArguments production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_EXPRESSION_WITH_TYPE_ARGUMENTS_H
#define TSCC_AST_NODES_IR_EXPRESSION_WITH_TYPE_ARGUMENTS_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Instantiates a base or generic expression with explicit type arguments.
 */
class ExpressionWithTypeArguments final : public SyntaxNode<Kind::EXPRESSION_WITH_TYPE_ARGUMENTS> {
public:

    using SyntaxNode<Kind::EXPRESSION_WITH_TYPE_ARGUMENTS>::SyntaxNode;

    /**
     * @brief Inspect the expression child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* Expression() const noexcept {
        return Child(0);
    }
};

}

#endif
