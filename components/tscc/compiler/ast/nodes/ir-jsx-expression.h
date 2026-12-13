/**
 * @file ir-jsx-expression.h
 * @brief Generated JsxExpression production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_JSX_EXPRESSION_H
#define TSCC_AST_NODES_IR_JSX_EXPRESSION_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Embeds a TypeScript expression in JSX content or an attribute.
 */
class JsxExpression final : public SyntaxNode<Kind::JSX_EXPRESSION> {
public:

    using SyntaxNode<Kind::JSX_EXPRESSION>::SyntaxNode;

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
