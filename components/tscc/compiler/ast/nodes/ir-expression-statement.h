/**
 * @file ir-expression-statement.h
 * @brief Generated ExpressionStatement production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_EXPRESSION_STATEMENT_H
#define TSCC_AST_NODES_IR_EXPRESSION_STATEMENT_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Evaluates an expression for its side effects.
 */
class ExpressionStatement final : public SyntaxNode<Kind::EXPRESSION_STATEMENT> {
public:

    using SyntaxNode<Kind::EXPRESSION_STATEMENT>::SyntaxNode;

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
