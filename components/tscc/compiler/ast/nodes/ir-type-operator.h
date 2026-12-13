/**
 * @file ir-type-operator.h
 * @brief Generated TypeOperator production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_TYPE_OPERATOR_H
#define TSCC_AST_NODES_IR_TYPE_OPERATOR_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Computes property keys, immutability or a unique symbol type.
 */
class TypeOperator final : public SyntaxNode<Kind::TYPE_OPERATOR> {
public:

    using SyntaxNode<Kind::TYPE_OPERATOR>::SyntaxNode;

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
