/**
 * @file ir-satisfies-expression.h
 * @brief Generated SatisfiesExpression production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_SATISFIES_EXPRESSION_H
#define TSCC_AST_NODES_IR_SATISFIES_EXPRESSION_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Checks assignability while retaining the expression's inferred type.
 */
class SatisfiesExpression final : public SyntaxNode<Kind::SATISFIES_EXPRESSION> {
public:

    using SyntaxNode<Kind::SATISFIES_EXPRESSION>::SyntaxNode;

    /**
     * @brief Inspect the operand child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* Operand() const noexcept {
        return Child(0);
    }

    /**
     * @brief Inspect the constraint child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* Constraint() const noexcept {
        return Child(1);
    }
};

}

#endif
