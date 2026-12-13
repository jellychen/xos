/**
 * @file ir-type-of-expression.h
 * @brief Generated TypeOfExpression production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_TYPE_OF_EXPRESSION_H
#define TSCC_AST_NODES_IR_TYPE_OF_EXPRESSION_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Computes the runtime type tag of the operand.
 */
class TypeOfExpression final : public SyntaxNode<Kind::TYPE_OF_EXPRESSION> {
public:

    using SyntaxNode<Kind::TYPE_OF_EXPRESSION>::SyntaxNode;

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
