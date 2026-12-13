/**
 * @file ir-call-expression.h
 * @brief Generated CallExpression production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_CALL_EXPRESSION_H
#define TSCC_AST_NODES_IR_CALL_EXPRESSION_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Invokes a callee with type arguments and evaluated runtime arguments.
 */
class CallExpression final : public SyntaxNode<Kind::CALL_EXPRESSION> {
public:

    using SyntaxNode<Kind::CALL_EXPRESSION>::SyntaxNode;

    /**
     * @brief Inspect the callee child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* Callee() const noexcept {
        return Child(0);
    }
};

}

#endif
