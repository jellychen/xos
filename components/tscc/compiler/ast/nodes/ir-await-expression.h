/**
 * @file ir-await-expression.h
 * @brief Generated AwaitExpression production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_AWAIT_EXPRESSION_H
#define TSCC_AST_NODES_IR_AWAIT_EXPRESSION_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Suspends the async computation until its operand settles.
 */
class AwaitExpression final : public SyntaxNode<Kind::AWAIT_EXPRESSION> {
public:

    using SyntaxNode<Kind::AWAIT_EXPRESSION>::SyntaxNode;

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
