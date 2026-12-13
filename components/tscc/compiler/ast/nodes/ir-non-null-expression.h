/**
 * @file ir-non-null-expression.h
 * @brief Generated NonNullExpression production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_NON_NULL_EXPRESSION_H
#define TSCC_AST_NODES_IR_NON_NULL_EXPRESSION_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Excludes null and undefined from the static type without a runtime check.
 */
class NonNullExpression final : public SyntaxNode<Kind::NON_NULL_EXPRESSION> {
public:

    using SyntaxNode<Kind::NON_NULL_EXPRESSION>::SyntaxNode;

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
