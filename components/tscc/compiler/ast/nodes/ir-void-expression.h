/**
 * @file ir-void-expression.h
 * @brief Generated VoidExpression production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_VOID_EXPRESSION_H
#define TSCC_AST_NODES_IR_VOID_EXPRESSION_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Evaluates the operand for effects and produces undefined.
 */
class VoidExpression final : public SyntaxNode<Kind::VOID_EXPRESSION> {
public:

    using SyntaxNode<Kind::VOID_EXPRESSION>::SyntaxNode;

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
